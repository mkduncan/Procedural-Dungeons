#!/usr/bin/env python3
"""Extract release notes for a specific version from CHANGELOG.md."""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def extract_version_notes(changelog_text: str, version: str) -> str:
    ver = version.lstrip("v")
    lines = changelog_text.splitlines()
    start_idx = None
    heading_line = None
    pat = re.compile(rf"^##\s+\[{re.escape(ver)}\](?:\s*-\s*(.*))?$")
    for idx, line in enumerate(lines):
        if pat.match(line.strip()):
            start_idx = idx + 1
            heading_line = line.strip()
            break
    if start_idx is None:
        raise RuntimeError(f"Version [{ver}] not found in CHANGELOG.md")

    body: list[str] = []
    for line in lines[start_idx:]:
        if line.startswith("## [") or re.match(r"^\[[^\]]+\]:\s+https?://", line):
            break
        body.append(line)

    while body and not body[0].strip():
        body.pop(0)
    while body and not body[-1].strip():
        body.pop()

    header = f"# Procedural-Dungeons v{ver}\n"
    if heading_line:
        m = pat.match(heading_line)
        if m and m.group(1):
            header = f"# Procedural-Dungeons v{ver} ({m.group(1).strip()})\n"
    return header + "\n" + "\n".join(body) + "\n"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("version", help="Version or tag (e.g. 2.2.0 or v2.2.0)")
    ap.add_argument("--changelog", type=Path, default=Path("CHANGELOG.md"))
    ap.add_argument("--out", type=Path, default=None, help="Optional output markdown file")
    args = ap.parse_args()

    notes = extract_version_notes(args.changelog.read_text(encoding="utf-8"), args.version)
    if args.out is not None:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(notes, encoding="utf-8", newline="\n")
    else:
        sys.stdout.write(notes)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
