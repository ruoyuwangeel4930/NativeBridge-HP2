"""Turn one compatible, locally supplied PC installation into a signed APK."""
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile
from zipfile import BadZipFile

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "out"
sys.path.insert(0, str(ROOT))
from mobile.data import pack
from scripts import dependencies, signing


def arguments():
    parser = argparse.ArgumentParser(prog="build-apk", description=__doc__,
                                     epilog="The repository supplies no game executables or assets.")
    parser.add_argument("game", type=Path, help="PC game folder containing a supported NFSHP2.exe")
    parser.add_argument("-o", "--output", type=Path, default=Path("HP2-ARM64-v078.apk"),
                        help="output APK (default: ./HP2-ARM64-v078.apk)")
    parser.add_argument("--check", action="store_true", help="validate only the game files, without network or writes")
    parser.add_argument("--offline", action="store_true", help="use cached archives only (ARCHIVES or out/archives)")
    parser.add_argument("--force", action="store_true", help="allow replacement of an existing output APK")
    return parser.parse_args()


def configure():
    if (platform.system(), platform.machine()) != ("Darwin", "arm64"):
        raise ValueError("This toolchain currently requires Apple silicon macOS and arm64 Python 3.11.")
    if any(c.isspace() for c in str(ROOT)):
        raise ValueError("Clone the repository to a path without spaces. Game and output paths may contain spaces.")
    sdk = Path(os.getenv("ANDROID_HOME") or os.getenv("ANDROID_SDK_ROOT") or
               Path.home() / "Library/Android/sdk").expanduser().resolve()
    ndk = Path(os.getenv("ANDROID_NDK_HOME", sdk / "ndk/27.1.12297006")).expanduser().resolve()
    java = Path(os.getenv("JAVA_HOME", "/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home"))
    if not (java / "bin/javac").is_file() and "JAVA_HOME" not in os.environ:
        java = Path(subprocess.check_output(["/usr/libexec/java_home", "-v", "17"], text=True).strip())
    java = java.expanduser().resolve()
    tools = sdk / "build-tools/35.0.0"
    required = [java / "bin" / name for name in ("java", "javac", "keytool", "javap")]
    required += [tools / name for name in ("aapt", "aapt2", "d8", "dexdump", "zipalign", "apksigner")]
    required += [sdk / "platforms/android-35/android.jar", ndk / "build/cmake/android.toolchain.cmake",
                 ndk / "toolchains/llvm/prebuilt/darwin-x86_64/bin/aarch64-linux-android28-clang",
                 ndk / "shader-tools/darwin-x86_64/spirv-val"]
    missing = [str(p) for p in required if not p.is_file()]
    missing += [t for t in ("clang", "clang++", "cmake", "ninja", "pkg-config", "shasum", "python3")
                if not shutil.which(t)]
    if missing:
        raise ValueError("Missing prerequisites (see README.md):\n  " + "\n  ".join(missing))
    if 'JAVA_VERSION="17' not in (java / "release").read_text():
        raise ValueError("Set JAVA_HOME to a JDK 17 installation.")
    os.environ.update(ANDROID_HOME=str(sdk), ANDROID_SDK_ROOT=str(sdk), ANDROID_NDK_HOME=str(ndk),
                      JAVA_HOME=str(java), PATH=str(java / "bin") + os.pathsep + os.environ["PATH"],
                      PYTHONDONTWRITEBYTECODE="1")


def destination(path, game, force):
    path = path.expanduser()
    dest = path.parent.resolve() / path.name
    if dest.suffix.lower() != ".apk" or dest.is_symlink() or (dest.exists() and not dest.is_file()):
        raise ValueError("Output must be a regular .apk file.")
    if dest.is_relative_to(game) or dest.is_relative_to(OUT):
        raise ValueError("Choose an APK destination outside the game and build cache directories.")
    if dest.exists() and not force:
        raise ValueError(f"{dest} already exists. Choose a new path or specify --force.")
    return dest


def export_apk(dest, force):
    report = json.loads((OUT / "mobile/package.json").read_text())
    apk = OUT / "mobile" / report["apk"]
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as work:
        pending = Path(work) / "verified.apk"
        shutil.copyfile(apk, pending)
        with pending.open("rb") as stream:
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
        if digest != report["sha256"]:
            raise ValueError("The exported APK does not match the verified package.")
        if force:
            os.replace(pending, dest)
        else:
            os.link(pending, dest)
    print(f"APK: {dest}\nSHA-256: {digest}\nKeep this APK private. It contains your local game files.")


def main():
    args = arguments()
    game = args.game.expanduser().resolve()
    pack.check_input(game)
    if args.check:
        return
    dest = destination(args.output, game, args.force)
    if ROOT.is_relative_to(game):
        raise ValueError("Keep this checkout outside the PC installation.")
    configure()
    cache = Path(os.getenv("ARCHIVES", OUT / "archives")).expanduser().resolve()
    store = Path(os.getenv("NB_SIGNING_DIR", Path.home() / ".config/nativebridge-hp2/signing")).expanduser().absolute()
    if store.resolve().is_relative_to(ROOT):
        raise ValueError("Keep NB_SIGNING_DIR outside the repository.")
    if any(p.resolve().is_relative_to(game) for p in (store, cache)):
        raise ValueError("Keep archives and signing files outside the game installation.")
    os.environ.update(ARCHIVES=str(cache), NB_DISC_DIR=str(game), NB_SIGNING_DIR=str(store))
    OUT.mkdir(exist_ok=True)
    with (OUT / "build.lock").open("a") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError as exc:
            raise ValueError("Another build is running in this checkout.") from exc
        dependencies.ensure(cache, args.offline)
        signing.prepare(store)
        print("Building and verifying the APK. The first build translates the game locally.", flush=True)
        subprocess.run(["bash", "mobile/build.sh"], cwd=ROOT, check=True)
        export_apk(dest, args.force)


if __name__ == "__main__":
    os.umask(0o077)
    try:
        main()
    except (OSError, ValueError, BadZipFile, subprocess.CalledProcessError) as exc:
        sys.exit(f"build-apk: {exc}")
    except KeyboardInterrupt:
        sys.exit("Build cancelled.")
