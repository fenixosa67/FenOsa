#!/usr/bin/env python3
r"""Measures how much of the code is still the same as in Throne 1.4.7, the project FenOsa started from.

A line counts as inherited when the same text (spaces and the product name ignored) is anywhere in Throne's sources.
Blank lines, comments, #include lines and lines shorter than 15 characters are left out: they say nothing about
origin. A changed line counts as own, so renaming things lowers the number without anything being rewritten; read it
together with docs/dev/REWRITE_STATUS.md. 3rdparty and generated files are not counted.

usage: python3 -I script/inherited_share.py <folder with Throne 1.4.7 sources> [--files FOLDER]
"""
import re
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SUFFIXES = {".cpp", ".h", ".hpp", ".mm", ".go", ".ui", ".js", ".html", ".css"}
BASES = ["src", "include", "core", "res", "tests"]
SKIPPED = re.compile(r"\.pb\.(go|cc|h)$|/gen/|srslist\.h$|/node_modules/")
NAME = re.compile(r"throne|fenosa", re.IGNORECASE)


def lines(path):
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        text = NAME.sub("@", re.sub(r"\s+", "", line))
        if len(text) >= 15 and not text.startswith(("//", "/*", "*", "#include", "<!--")):
            yield text


def files(root):
    for base in BASES:
        for path in sorted((root / base).rglob("*")):
            name = path.relative_to(root).as_posix()
            if path.suffix in SUFFIXES and path.is_file() and not SKIPPED.search(name):
                yield name, path


def main():
    if len(sys.argv) not in (2, 4):
        sys.exit(__doc__)
    origin = {line for _, path in files(Path(sys.argv[1])) for line in lines(path)}
    if not origin:
        sys.exit("no sources in " + sys.argv[1])
    only = sys.argv[3].rstrip("/") + "/" if len(sys.argv) == 4 else None
    groups = defaultdict(lambda: [0, 0])
    for name, path in files(ROOT):
        if only and not name.startswith(only):
            continue
        key = name if only else "/".join(name.split("/")[:2 if name.count("/") < 3 else 3])
        for line in lines(path):
            for count in (groups[key], groups[""]):
                count[0] += 1
                count[1] += line in origin
    total = groups.pop("")
    print("   lines  inherited")
    for key, (count, same) in sorted(groups.items(), key=lambda g: -g[1][0]):
        print(f"{count:8}  {same / count:8.0%}  {key}")
    print(f"{total[0]:8}  {total[1] / max(total[0], 1):8.1%}  total")


if __name__ == "__main__":
    main()
