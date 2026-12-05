#!/usr/bin/env python3
"""Fail if the repository still contains Qt build/source dependencies."""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


SKIP_DIRS = {
    ".git",
    ".cxx",
    ".idea",
    ".vscode",
    "build",
    "third_party",
    "glm",
    "GLFW",
    "json",
    "jsoncpp",
    "libs",
}

SOURCE_SUFFIXES = {".c", ".cc", ".cpp", ".h", ".hpp"}
CMAKE_NAMES = {"CMakeLists.txt"}

PATTERNS = (
    re.compile(r"find_package\s*\(\s*Qt", re.IGNORECASE),
    re.compile(r"Qt[56]?::"),
    re.compile(r"#\s*include\s*<Q"),
    re.compile(r"\bAUTOUIC\b"),
    re.compile(r"\bAUTOMOC\b"),
    re.compile(r"\bAUTORCC\b"),
    re.compile(r"\bqt_console\b"),
)


def should_skip(path: Path) -> bool:
    return any(part in SKIP_DIRS for part in path.parts)


def iter_files(root: Path):
    roots = (
        root / "code" / "renderer" / "src",
        root / "code" / "include" / "renderer",
        root / "project",
        root / "cmake",
    )
    for base in roots:
        if not base.exists():
            continue
        for path in base.rglob("*"):
            if not path.is_file() or should_skip(path):
                continue
            if path.suffix.lower() in SOURCE_SUFFIXES or path.name in CMAKE_NAMES or path.suffix == ".cmake":
                yield path

    for path in root.glob("CMakeLists.txt"):
        yield path


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--repo-root", type=Path, required=True)
    args = parser.parse_args()

    errors = []
    for path in iter_files(args.repo_root.resolve()):
        try:
            text = path.read_text(encoding="utf-8", errors="ignore")
        except OSError as error:
            errors.append(f"{path}: {error}")
            continue
        for line_number, line in enumerate(text.splitlines(), 1):
            if any(pattern.search(line) for pattern in PATTERNS):
                errors.append(f"{path}:{line_number}: {line.strip()}")

    if errors:
        for error in errors:
            print(f"ERROR: {error}", file=sys.stderr)
        return 1

    print("no Qt dependencies found")
    return 0


if __name__ == "__main__":
    sys.exit(main())