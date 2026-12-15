"""Inspect the exact bytes staged in Git, including files added with git add -f."""
from pathlib import Path, PurePosixPath
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
TOP = {".gitignore", ".gitattributes", "build-apk", "LICENSE", "mobile/targets.json"}
DIRS = {"hp2", "mobile", "oss", "vk", "scripts", "docs"}
SOURCE = {".py", ".java", ".xml", ".sh", ".c", ".cpp", ".h", ".inc", ".vert", ".md"}
BLOCKED = {"out", ".signing", "generated", "private", "saves", "captures", "logs",
           "nfshp2", "codex_handoff.md", "secret", ".env", "local.properties"}
SENSITIVE = re.compile(
    r"-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY-----|"
    r"\b(?:gh[pousr]_[A-Za-z0-9]{30,}|github_pat_[A-Za-z0-9_]{40,})\b|"
    r"(?:/Users/|/home/)[a-zA-Z0-9_-]+/|"
    r"(?i:\b(?:password|token|api_key)\s*=\s*[\"'][^\s\"']{12,}[\"'])"
)


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT)


def inspect(path, mode, oid):
    if mode not in {"100644", "100755"}:
        return "unexpected file mode"
    if BLOCKED.intersection(part.casefold() for part in path.parts):
        return "private path"
    if str(path) not in TOP:
        if path.suffix not in SOURCE or (len(path.parts) == 1 and path.suffix != ".md"):
            return "unexpected file type"
        if len(path.parts) > 1 and path.parts[0] not in DIRS:
            return "unexpected source directory"
    if int(git("cat-file", "-s", oid)) > 256 * 1024:
        return "oversized file"
    try:
        text = git("cat-file", "blob", oid).decode("utf-8")
    except UnicodeDecodeError:
        return "binary file"
    if "\0" in text or text.startswith("version https://git-lfs.github.com/spec/"):
        return "binary content or Git LFS pointer"
    if SENSITIVE.search(text):
        return "possible credential or personal path"
    if path.suffix == ".md":
        for target in re.findall(r"\]\(([^)]+)\)", text):
            if "://" in target or target.startswith("#"):
                continue
            dest = (ROOT / path.parent / target.split("#", 1)[0]).resolve()
            if not dest.is_relative_to(ROOT) or not dest.exists():
                return f"invalid local link to {target}"
    return None


def main():
    entries = git("ls-files", "--stage", "-z").decode().split("\0")
    errors = 0
    for entry in filter(None, entries):
        meta, filename = entry.split("\t", 1)
        mode, oid, stage = meta.split()
        reason = "unmerged index" if stage != "0" else inspect(PurePosixPath(filename), mode, oid)
        if reason:
            print(f"{filename}: {reason}", file=sys.stderr)
            errors += 1
    if errors or len(entries) < 2:
        sys.exit("Index audit failed.")
    print(f"Index audit passed for {len(entries)-1} tracked text files. Review the diff before publishing.")


if __name__ == "__main__":
    main()
