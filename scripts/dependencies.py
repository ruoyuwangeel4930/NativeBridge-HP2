"""Fetch only pinned toolchain dependencies. The build checks all trees before use."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from urllib.parse import urlsplit
from zipfile import ZipFile

from oss import prepare
from oss.deps.source import SOURCES
from oss.dx import build as dx


def sources():
    yield ("sp00nznet/pcrecomp", prepare.COMMIT, "pcrecomp-main.zip", prepare.TREE_SHA256)
    for name, repo in (("SDL", "libsdl-org/SDL"), ("glslang", "KhronosGroup/glslang")):
        alt, commit, tree = SOURCES[name]
        yield repo, commit, alt + ".zip", tree
    owners = {"dxvk": "doitsujin", "libdisplay-info": "doitsujin",
              "Vulkan-Headers": "KhronosGroup", "SPIRV-Headers": "KhronosGroup",
              "mingw-directx-headers": "Joshua-Ashton"}
    for name, commit, tree, _ in dx.TREES:
        yield owners[name] + "/" + name, commit, "dxvk-2.6.1.zip" if name == "dxvk" else None, tree


def fetch(url, dest):
    subprocess.run(["curl", "--fail", "--silent", "--show-error", "--location",
                    "--proto", "=https", "--retry", "2", "--connect-timeout", "20",
                    "--max-time", "300", "--max-filesize", "134217728", "-o", dest, url],
                   check=True)


def wheel_url(filename, expected, work):
    project, version, _ = filename.split("-", 2)
    index = work / "index.json"
    fetch(f"https://pypi.org/pypi/{project}/{version}/json", index)
    for item in json.loads(index.read_text())["urls"]:
        if (item["filename"] == filename and item["digests"]["sha256"] == expected
                and urlsplit(item["url"]).hostname == "files.pythonhosted.org"):
            return item["url"]
    raise ValueError(f"No matching wheel in PyPI metadata for {filename}")


def verify_source(path, commit, expected):
    with ZipFile(path) as archive:
        if archive.comment != commit.encode() or sum(m.file_size for m in archive.infolist()) > 128 * 1024**2:
            raise ValueError(f"Unexpected source archive or revision: {path.name}")
        if prepare.tree_hash(archive) != expected:
            raise ValueError(f"Source tree hash mismatch: {path.name}")


def ensure(cache: Path, offline: bool) -> None:
    missing = []
    for repo, commit, alt, tree in sources():
        name = f"{repo.split('/')[-1]}-{commit}.zip"
        if not (cache / name).is_file() and not (alt and (cache / alt).is_file()):
            missing.append((name, repo, commit, tree))
    for name, digest in {**prepare.WHEELS, dx.WHEEL: dx.MESON_SHA256}.items():
        if not (cache / name).is_file():
            missing.append((name, None, None, digest))
    if not missing:
        return
    if offline:
        raise ValueError(f"Missing offline files in {cache}: " + ", ".join(m[0] for m in missing))
    if not shutil.which("curl"):
        raise ValueError("Install curl or provide all local archives with ARCHIVES and --offline.")
    cache.mkdir(parents=True, exist_ok=True)
    for name, repo, commit, digest in missing:
        print(f"Fetching {name}", flush=True)
        with tempfile.TemporaryDirectory(dir=cache) as folder:
            tmp = Path(folder)
            path = tmp / name
            if repo:
                fetch(f"https://codeload.github.com/{repo}/zip/{commit}", path)
                verify_source(path, commit, digest)
            else:
                fetch(wheel_url(name, digest, tmp), path)
                if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
                    raise ValueError(f"Wheel hash mismatch: {name}")
            os.replace(path, cache / name)
