#!/usr/bin/env python3
"""Generate or check the clickable Table of Contents and verbatim shader listings in SPECIFICATION.md."""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

TOC_START = "<!-- SPEC-TOC-START -->"
TOC_END = "<!-- SPEC-TOC-END -->"
SHADER_START_RE = re.compile(r"<!--\s*SHADER-SYNC-START:\s*([^\s>]+)\s*-->")
SHADER_END_TEMPLATE = "<!-- SHADER-SYNC-END: {rel} -->"


def github_slug(heading: str, seen: dict[str, int]) -> str:
    # Match GitHub's GFM heading anchor algorithm (ASCII/Unicode word chars, spaces -> '-', strip punctuation)
    s = heading.strip().lower()
    # Strip markdown code backticks and inline formatting markers
    s = s.replace("`", "").replace("*", "").replace("_", "")
    # Remove LaTeX inline delimiters while keeping inner text readable
    s = re.sub(r"\\text\{([^}]*)\}", r"\1", s)
    s = re.sub(r"\\mathbb\{([^}]*)\}", r"\1", s)
    s = s.replace("$", "").replace("\\", "")
    # Replace whitespace with hyphen, drop non-alphanumeric except hyphen
    out_chars: list[str] = []
    for ch in s:
        if ch.isalnum() or ch in (" ", "-"):
            out_chars.append(ch)
    slug = "".join(out_chars).replace(" ", "-")
    slug = re.sub(r"-{2,}", "-", slug).strip("-")
    count = seen.get(slug, 0)
    seen[slug] = count + 1
    return slug if count == 0 else f"{slug}-{count}"


def build_toc(spec_text: str) -> str:
    lines: list[str] = []
    seen: dict[str, int] = {}
    in_fence = False
    for raw in spec_text.splitlines():
        stripped = raw.strip()
        if stripped.startswith("```"):
            in_fence = not in_fence
            continue
        if in_fence:
            continue
        m = re.match(r"^(#{1,2})\s+(.*)$", raw)
        if not m:
            continue
        level = len(m.group(1))
        title = m.group(2).strip()
        if title.startswith("Procedural Dungeons") or title.startswith("Table of Contents") or title.startswith("ISLWE"):
            # Skip top-level document title and the TOC heading itself
            if level == 1 and not title.startswith("Part "):
                continue
            if title.lower().startswith("table of contents"):
                continue
        slug = github_slug(title, seen)
        if level == 1:
            lines.append(f"- [**{title}**](#{slug})")
        else:
            lines.append(f"  - [{title}](#{slug})")
    return "\n".join(lines)


def sync_spec_text(repo_root: Path, spec_text: str) -> tuple[str, list[str]]:
    errors: list[str] = []
    updated = spec_text

    # 1. Sync shader blocks between <!-- SHADER-SYNC-START: path --> and <!-- SHADER-SYNC-END: path -->
    pos = 0
    out_parts: list[str] = []
    synced_shaders = 0
    while True:
        m = SHADER_START_RE.search(updated, pos)
        if not m:
            out_parts.append(updated[pos:])
            break
        rel = m.group(1).strip()
        end_marker = SHADER_END_TEMPLATE.format(rel=rel)
        end_idx = updated.find(end_marker, m.end())
        if end_idx < 0:
            errors.append(f"SPECIFICATION.md missing closing marker `{end_marker}`")
            out_parts.append(updated[pos:])
            break
        shader_path = repo_root / rel
        if not shader_path.is_file():
            errors.append(f"Shader file referenced by SPECIFICATION.md does not exist: {rel}")
            out_parts.append(updated[pos : end_idx + len(end_marker)])
            pos = end_idx + len(end_marker)
            continue
        shader_src = shader_path.read_text(encoding="utf-8").rstrip("\n")
        replacement = f"{m.group(0)}\n```glsl\n{shader_src}\n```\n{end_marker}"
        out_parts.append(updated[pos : m.start()])
        out_parts.append(replacement)
        pos = end_idx + len(end_marker)
        synced_shaders += 1
    updated = "".join(out_parts)

    if synced_shaders == 0:
        errors.append("SPECIFICATION.md contains no SHADER-SYNC-START blocks for §16.3 shaders")

    # 2. Sync clickable TOC between <!-- SPEC-TOC-START --> and <!-- SPEC-TOC-END -->
    t_start = updated.find(TOC_START)
    t_end = updated.find(TOC_END)
    if t_start < 0 or t_end < 0 or t_end < t_start:
        errors.append("SPECIFICATION.md missing <!-- SPEC-TOC-START --> / <!-- SPEC-TOC-END --> markers")
    else:
        toc_md = build_toc(updated)
        updated = (
            updated[: t_start + len(TOC_START)]
            + "\n"
            + toc_md
            + "\n"
            + updated[t_end:]
        )

    return updated, errors


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parent.parent)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument("--check", action="store_true", help="Fail if SPECIFICATION.md TOC or shader blocks drifted")
    mode.add_argument("--update", action="store_true", help="Rewrite SPECIFICATION.md TOC and shader blocks in place")
    args = ap.parse_args()

    repo_root = args.repo_root.resolve()
    spec_path = repo_root / "SPECIFICATION.md"
    orig = spec_path.read_text(encoding="utf-8")
    synced, errors = sync_spec_text(repo_root, orig)
    if errors:
        print("Spec sync FAILED:", file=sys.stderr)
        for e in errors:
            print(f"  - {e}", file=sys.stderr)
        return 1

    if args.update:
        if synced != orig:
            spec_path.write_text(synced, encoding="utf-8", newline="\n")
            print("Updated SPECIFICATION.md clickable TOC and §16.3 verbatim shader listings.")
        else:
            print("SPECIFICATION.md TOC and §16.3 shader listings are already up to date.")
        return 0

    if synced != orig:
        print(
            "SPECIFICATION.md TOC or §16.3 verbatim shader listings drifted from sources. "
            "Run `python scripts/sync_spec.py --update`.",
            file=sys.stderr,
        )
        return 1

    print("OK: SPECIFICATION.md clickable TOC and all §16.3 shader listings match sources verbatim.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
