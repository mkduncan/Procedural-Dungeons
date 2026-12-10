#!/usr/bin/env python3
"""Validate specification § citations, TOC anchors, and §14.4 / §14.5 verbatim listings."""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

TOC_START = "<!-- SPEC-TOC-START -->"
TOC_END = "<!-- SPEC-TOC-END -->"
SPEC_CITE_RE = re.compile(r"§(\d+(?:\.\d+)*)")
IGNORED_ROOT_FILES = {
    "SESSION_STATE.md",
    "islwe_monolithic_specification_v3_0_2.md",
    "UPG_ISLWE_Monolithic_Specification_v2.2.1.md",
}
CITE_SCAN_EXTS = {".cpp", ".hpp", ".h", ".c", ".md", ".cmake", ".py", ".txt"}


def active_spec_path(repo_root: Path) -> Path:
    draft = repo_root / "SPECIFICATION-3.0.3.md"
    return draft if draft.is_file() else (repo_root / "SPECIFICATION.md")


def github_slug(heading: str, seen: dict[str, int]) -> str:
    s = heading.strip().lower()
    s = s.replace("`", "").replace("*", "").replace("_", "")
    s = re.sub(r"\\text\{([^}]*)\}", r"\1", s)
    s = re.sub(r"\\mathbb\{([^}]*)\}", r"\1", s)
    s = s.replace("$", "").replace("\\", "")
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
            if level == 1 and not title.startswith("Part "):
                continue
            if title.lower().startswith("table of contents"):
                continue
        if title.startswith("Infinite Subterranean Living-World Engine") or title.startswith(
            "Unified Standalone Monolithic"
        ):
            continue
        slug = github_slug(title, seen)
        if level == 1:
            lines.append(f"- [**{title}**](#{slug})")
        else:
            lines.append(f"  - [{title}](#{slug})")
    return "\n".join(lines)


def parse_spec_headings(spec_path: Path) -> set[str]:
    spec = spec_path.read_text(encoding="utf-8")
    headings: set[str] = set()
    in_fence = False
    for line in spec.splitlines():
        if line.strip().startswith("```"):
            in_fence = not in_fence
            continue
        if in_fence:
            continue
        m = re.match(r"^#{1,4}\s+(.*)$", line)
        if not m:
            continue
        title = m.group(1).strip()
        sm = re.match(r"^(\d+(?:\.\d+)*)\b", title)
        if sm:
            headings.add(sm.group(1))
        pm = re.match(r"^Part\s+(\d+)\b", title)
        if pm:
            headings.add(pm.group(1))
    return headings


def list_scan_paths(repo_root: Path) -> list[Path]:
    res = subprocess.run(
        ["git", "-C", str(repo_root), "ls-files"],
        capture_output=True,
        text=True,
        encoding="utf-8",
        check=False,
    )
    if res.returncode == 0 and res.stdout.strip():
        candidates = [repo_root / line.strip() for line in res.stdout.splitlines() if line.strip()]
    else:
        candidates = sorted(repo_root.rglob("*"))
    out: list[Path] = []
    for path in sorted(candidates):
        if not path.is_file():
            continue
        rel = path.relative_to(repo_root).as_posix()
        if rel.startswith(("build/", ".git/", "docs/images/")) or rel in IGNORED_ROOT_FILES:
            continue
        if path.suffix.lower() not in CITE_SCAN_EXTS:
            continue
        out.append(path)
    return out


def verify_spec_citations(repo_root: Path) -> tuple[int, list[str]]:
    spec_path = active_spec_path(repo_root)
    headings = parse_spec_headings(spec_path)
    skip_legacy_spec = spec_path.name == "SPECIFICATION-3.0.3.md"
    errors: list[str] = []
    total_cites = 0
    for path in list_scan_paths(repo_root):
        rel = path.relative_to(repo_root).as_posix()
        if skip_legacy_spec and rel == "SPECIFICATION.md":
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for idx, line in enumerate(text.splitlines(), start=1):
            for m in SPEC_CITE_RE.finditer(line):
                sec = m.group(1)
                total_cites += 1
                if sec not in headings:
                    errors.append(f"{rel}:{idx}: unresolved specification citation §{sec}")
    return total_cites, errors


def _extract_section_fenced_block(spec_text: str, heading_prefix: str, lang: str) -> tuple[int, int, str] | None:
    lines = spec_text.splitlines(keepends=True)
    in_sec = False
    fence_open = f"```{lang}"
    start_char = -1
    char_pos = 0
    body_lines: list[str] = []
    for line in lines:
        stripped = line.strip()
        if not in_sec:
            if stripped.startswith(heading_prefix):
                in_sec = True
        else:
            if start_char < 0 and stripped.startswith("## ") and not stripped.startswith(heading_prefix):
                return None
            if start_char < 0:
                if stripped == fence_open:
                    start_char = char_pos + len(line)
                    body_lines = []
            else:
                if stripped == "```":
                    end_char = char_pos
                    return start_char, end_char, "".join(body_lines)
                body_lines.append(line)
        char_pos += len(line)
    return None


def _find_repo_source_file(repo_root: Path, filename: str) -> Path | None:
    for p in list_scan_paths(repo_root):
        if p.name == filename:
            return p
    for p in sorted(repo_root.rglob(filename)):
        rel = p.relative_to(repo_root).as_posix()
        if p.is_file() and not rel.startswith(("build/", ".git/")):
            return p
    return None


def sync_or_check_verbatim_sections(repo_root: Path, spec_text: str, update: bool) -> tuple[str, int, list[str]]:
    errors: list[str] = []
    updated = spec_text
    targets = [
        ("## 14.4 ", "glsl", "visbuffer_shade.comp"),
        ("## 14.5 ", "c", "upg_backend_v1.h"),
    ]
    verified_sources = 0
    for heading_prefix, lang, filename in targets:
        block = _extract_section_fenced_block(updated, heading_prefix, lang)
        if block is None:
            errors.append(f"Active specification missing `{lang}` fenced code block in `{heading_prefix.strip()}`")
            continue
        start_char, end_char, spec_src = block
        if not spec_src.strip():
            errors.append(f"Empty `{lang}` fenced code block in `{heading_prefix.strip()}`")
            continue
        src_path = _find_repo_source_file(repo_root, filename)
        if src_path is None:
            continue
        verified_sources += 1
        file_src = src_path.read_text(encoding="utf-8").replace("\r\n", "\n").rstrip("\n") + "\n"
        norm_spec = spec_src.replace("\r\n", "\n").rstrip("\n") + "\n"
        if file_src != norm_spec:
            if update:
                updated = updated[:start_char] + file_src + updated[end_char:]
            else:
                rel_src = src_path.relative_to(repo_root).as_posix()
                errors.append(
                    f"{heading_prefix.strip()} fenced `{lang}` block drifted from verbatim source `{rel_src}`"
                )
    return updated, verified_sources, errors


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parent.parent)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument("--check", action="store_true", help="Verify § citations, TOC, and §14.4/§14.5 verbatim listings")
    mode.add_argument("--update", action="store_true", help="Sync §14.4/§14.5 blocks (and marked TOC if present)")
    args = ap.parse_args()

    repo_root = args.repo_root.resolve()
    spec_path = active_spec_path(repo_root)
    if not spec_path.is_file():
        print(f"ERROR: active specification not found at {spec_path}", file=sys.stderr)
        return 1

    orig = spec_path.read_text(encoding="utf-8")
    errors: list[str] = []

    if "## Table of Contents" not in orig:
        errors.append(f"{spec_path.name} missing `## Table of Contents` section")

    updated, verified_sources, sec_errors = sync_or_check_verbatim_sections(repo_root, orig, update=args.update)
    errors.extend(sec_errors)

    t_start = updated.find(TOC_START)
    t_end = updated.find(TOC_END)
    if t_start >= 0 and t_end > t_start:
        toc_md = build_toc(updated)
        updated = updated[: t_start + len(TOC_START)] + "\n" + toc_md + "\n" + updated[t_end:]

    cite_count, cite_errors = verify_spec_citations(repo_root)
    errors.extend(cite_errors)

    if errors:
        print("Spec sync / citation check FAILED:", file=sys.stderr)
        for e in errors[:50]:
            print(f"  - {e}", file=sys.stderr)
        if len(errors) > 50:
            print(f"  ... and {len(errors) - 50} more errors", file=sys.stderr)
        return 1

    if args.update:
        if updated != orig:
            spec_path.write_bytes(updated.replace("\r\n", "\n").encode("utf-8"))
            print(f"Updated {spec_path.name} (§14.4/§14.5 verbatim listings synced; {cite_count} § citations valid).")
        else:
            print(f"{spec_path.name} already in sync ({cite_count} § citations valid).")
        return 0

    src_note = (
        f"{verified_sources} §14.4/§14.5 source file(s) matched verbatim"
        if verified_sources > 0
        else "§14.4/§14.5 blocks present (sources arrive in Phases 1 & 10)"
    )
    print(f"OK: {spec_path.name} valid — {cite_count} § citations resolved, TOC present, {src_note}.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
