#!/usr/bin/env python3
"""Reject place-finding and seed-finding search loops inside tests/.

Standing rule: tests must evaluate fixed, named coordinates and seeds rather than
scanning seeds, chunks, or macros until a boolean flag becomes true.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import re
import sys
import tempfile


COMMENT_RE = re.compile(r"//[^\n]*|/\*.*?\*/", re.DOTALL)
HEADER_EARLY_EXIT_RE = re.compile(r"(&&\s*!\s*[A-Za-z_]\w*|\|\|\s*[A-Za-z_]\w*)")
BODY_FLAG_SET_RE = re.compile(
    r"\b(?:found|verified|matched|done|neighbor_beat_home|got_it|hit_plan)[A-Za-z0-9_]*\s*=\s*true\b"
    r"|\bbreak\s*;"
)
SEARCH_DOMAIN_RE = re.compile(
    r"\b(?:seed128_from_u64|WorldSeed|Seed128|try_s|seed_\w+|MacroCoord|ChunkCoord3D|"
    r"ensure_plan\s*\(|sample_macro_batholith\s*\(|sample_pluton_block\s*\(|sample_province\s*\(|"
    r"wx_c|wy_c|wz_c|mx|mz)\b"
)
# Exclude legitimate fixed-array / entity-snapshot range-for loops (single ':' separator, never '::').
RANGE_FOR_RE = re.compile(r"^\s*for\s*\([^;]*?(?<!:):(?!:)[^;]*\)\s*$")


def strip_comments_preserve_lines(text: str) -> str:
    def _repl(match: re.Match[str]) -> str:
        return "\n" * match.group(0).count("\n")

    return COMMENT_RE.sub(_repl, text)


def _extract_balanced(text: str, start_idx: int, open_ch: str, close_ch: str) -> int:
    depth = 0
    for i in range(start_idx, len(text)):
        ch = text[i]
        if ch == open_ch:
            depth += 1
        elif ch == close_ch:
            depth -= 1
            if depth == 0:
                return i
    return -1


def scan_source(text: str, rel_label: str) -> list[str]:
    clean = strip_comments_preserve_lines(text)
    violations: list[str] = []
    for match in re.finditer(r"\b(for|while)\s*\(", clean):
        paren_start = match.end() - 1
        paren_end = _extract_balanced(clean, paren_start, "(", ")")
        if paren_end < 0:
            continue
        header = clean[match.start() : paren_end + 1]
        if RANGE_FOR_RE.match(header):
            continue
        # Only inspect classic loops with numeric/search headers.
        if not HEADER_EARLY_EXIT_RE.search(header):
            continue
        body_start = clean.find("{", paren_end + 1)
        semi = clean.find(";", paren_end + 1)
        if body_start != -1 and (semi == -1 or body_start < semi):
            body_end = _extract_balanced(clean, body_start, "{", "}")
            body = clean[body_start : body_end + 1] if body_end != -1 else clean[body_start:]
        else:
            body = clean[paren_end + 1 : semi + 1] if semi != -1 else ""
        # Require an explicit search domain indicator in the header or body.
        window = header + "\n" + body
        if not SEARCH_DOMAIN_RE.search(window):
            continue
        # Confirm an early-exit flag mutation or break exists (or header itself checks !flag).
        if HEADER_EARLY_EXIT_RE.search(header) and (BODY_FLAG_SET_RE.search(body) or "continue;" in body):
            line_no = clean.count("\n", 0, match.start()) + 1
            snippet = " ".join(header.split())[:110]
            violations.append(f"{rel_label}:{line_no}: forbidden test search loop: {snippet}")
    return violations


def scan_tests_dir(repo_root: Path) -> list[str]:
    tests_dir = repo_root / "tests"
    if not tests_dir.is_dir():
        return [f"tests directory not found: {tests_dir}"]
    violations: list[str] = []
    for p in sorted(tests_dir.rglob("*")):
        if p.suffix not in {".cpp", ".hpp", ".h"} or not p.is_file():
            continue
        rel = p.relative_to(repo_root).as_posix()
        violations.extend(scan_source(p.read_text(encoding="utf-8"), rel))
    return violations


def run_self_test() -> int:
    # 1. Planted macro batholith scan (gate_4:996-1019 pattern)
    p_bath = """
    bool verified_batholith = false;
    for (std::int64_t mx = 0; mx < 8 && !verified_batholith; ++mx) {
        for (std::int64_t mz = 0; mz < 8 && !verified_batholith; ++mz) {
            if (!sample_macro_batholith(gctx, MacroCoord{mx, 0, mz}, &c, &r)) continue;
            verified_batholith = true;
        }
    }
    """
    assert scan_source(p_bath, "planted_batholith.cpp"), "Failed to reject batholith scan"

    # 2. Planted 64-seed midpoint scan (gate_4:3454-3473 pattern)
    p_mid = """
    bool verified_real_midpoint = false;
    for (std::uint64_t try_s = 1ull; try_s <= 64ull && !verified_real_midpoint; ++try_s) {
        tc.world_key = derive_world_key(seed128_from_u64(0x9001ull, try_s));
        if (p_mid.id == id0) verified_real_midpoint = true;
    }
    """
    assert scan_source(p_mid, "planted_midpoint.cpp"), "Failed to reject 64-seed midpoint scan"

    # 3. Planted 64-seed 5.1-R1a corner scan (gate_4:3476-3488 pattern)
    p_corner = """
    bool neighbor_beat_home = false;
    for (std::uint64_t try_s = 1ull; try_s <= 64ull && !neighbor_beat_home; ++try_s) {
        tc.world_key = derive_world_key(seed128_from_u64(0x9002ull, try_s));
        if (pc.id != home_id) neighbor_beat_home = true;
    }
    """
    assert scan_source(p_corner, "planted_corner.cpp"), "Failed to reject 64-seed corner scan"

    # 4. Planted chunk scan with done flag (gate_8:681-696 pattern)
    p_g8 = """
    bool done = false;
    for (std::int64_t wz_c = -3; wz_c <= 3 && !done; ++wz_c) {
        for (std::int64_t wx_c = -3; wx_c <= 3 && !done; ++wx_c) {
            const auto wp = streamer.ensure_plan(wx_c, wy_c, wz_c);
            if (wp->has_water && wp->portal_down) done = true;
        }
    }
    """
    assert scan_source(p_g8, "planted_g8.cpp"), "Failed to reject chunk scan with done flag"

    # 5. Legitimate fixed-array, entity-snapshot, and tick loops MUST pass
    legit = """
    for (const auto& cc : kFixedChunks) {
        st.teleport_to_chunk(cc.x, cc.y, cc.z, lx, ly, lz, false);
    }
    for (const auto& e : st.snapshot_entities()) {
        if (e.active) { found = true; break; }
    }
    for (int t = 0; t < 20 && !wec.Xi.caravans.empty(); ++t) {
        step_world_tick(wec, 1200);
    }
    // Comment mentioning for (int mx = 0; mx < 8 && !found; ++mx) { found = true; }
    """
    assert scan_source(legit, "legit.cpp") == [], f"False positive: {scan_source(legit, 'legit.cpp')}"

    # End-to-end temp directory check
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        (root / "tests").mkdir()
        (root / "tests" / "bad.cpp").write_text(p_g8, encoding="utf-8")
        assert scan_tests_dir(root), "Temp directory scan failed to catch planted search loop"

    print("OK: check_test_search_loops.py self-test passed (4/4 planted search loops rejected, legitimate loops accepted).")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parent.parent)
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        return run_self_test()
    violations = scan_tests_dir(args.repo_root)
    if violations:
        print("FAIL: forbidden test search loop(s) detected:", file=sys.stderr)
        for v in violations:
            print(f"  - {v}", file=sys.stderr)
        return 1
    print("OK: zero place-finding or seed-finding search loops found in tests/.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
