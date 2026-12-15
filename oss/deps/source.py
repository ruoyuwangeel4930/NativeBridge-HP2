"""Verify a local GitHub ZIP by its contents before extracting to the build tree."""
from hashlib import sha256
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from zipfile import ZipFile

# Archive compression and the top-level directory can change between URLs.
# Hash each relative path in order followed by NUL and the raw SHA-256 of its file.
SOURCES = {
    "SDL": (
        "SDL-release-3.4.10",
        "8e37db5e797b6167f3a00d697d816a684bd259c7",
        "c00cd80776de8d799a864530ecf6b2aa59a6cd17eff1902bb955814cb3196df3",
    ),
    "glslang": (
        "glslang-main",
        "1464ad159135ddc44e9c0a398d29e29ef833061f",
        "d67db8a692307c2aeb614b7c43a9b44633f519edbf69f171ff0d0bd58b057e65",
    ),
}


def prepare(source_dir, project):
    directory, commit, expected = SOURCES[project]
    archive = source_dir / f"{project}-{commit}.zip"
    if not archive.is_file():
        archive = source_dir / f"{directory}.zip"
    if not archive.is_file():
        raise SystemExit(f"Expected {archive} or {project}-{commit}.zip in {source_dir}")
    with ZipFile(archive) as z:
        entries = sorted(z.infolist(), key=lambda e: e.filename)
        if not entries or sum(e.file_size for e in entries) > 128 * 1024**2:
            raise SystemExit("Invalid archive or exceeded size limit")
        prefix = entries[0].filename.split("/")[0] + "/"
        tree = sha256()
        files = []
        for entry in entries:
            if entry.is_dir():
                continue
            name = entry.filename[len(prefix):]
            if not entry.filename.startswith(prefix) or {"", ".", ".."}.intersection(name.split("/")):
                raise SystemExit("Invalid archive path")
            files.append((entry, name))
            tree.update(name.encode() + b"\0" + sha256(z.read(entry)).digest())
        if tree.hexdigest() != expected:
            raise SystemExit(f"{archive} did not match pinned {project} commit {commit}")
        target = Path(directory)
        # Reuse only an extraction of this exact source tree.
        marker = ".extracted-" + expected
        if not (target / marker).is_file():
            if target.exists():
                raise SystemExit(f"Unexpected existing extraction at {target.resolve()}")
            with TemporaryDirectory(dir=".") as temp:
                stage = Path(temp) / directory
                for entry, name in files:
                    path = stage / name
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_bytes(z.read(entry))
                    if entry.external_attr >> 16 & 0o111:
                        path.chmod(0o755)
                (stage / marker).touch()
                stage.rename(target)
        print("Verified", project, commit)


if __name__ == "__main__":
    prepare(Path(sys.argv[1]), sys.argv[2])
