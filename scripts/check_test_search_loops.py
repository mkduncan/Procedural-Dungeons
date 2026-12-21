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
HEADER_EARLY_EXIT_FLAG_RE = re.compile(r"(?:&&\s*!\s*|\|\|\s*)([A-Za-z_]\w*)(?!\s*[.(])")
BODY_FLAG_SET_RE = re.compile(
    r"\b(?:found|verified|matched|done|neighbor_beat_home|got_it|hit_plan)[A-Za-z0-9_]*\s*=\s*true\b"
    r"|\bbreak\s*;"
)
SEARCH_DOMAIN_RE = re.compile(
    r"(?:\b(?:seed128_from_u64|WorldSeed|Seed128|try_s|seed_\w+|MacroCoord|ChunkCoord3D|"
    r"ensure_plan\s*\(|sample_macro_batholith\s*\(|sample_pluton_block\s*\(|sample_province\s*\(|"
    r"place_chalk_blaze\s*\(|eval_local_sdf\s*\(|triggered_collapse|"
    r"wx_c|wy_c|wz_c|mx|mz)\b|"
    r"\bstrike_survey_hammer\s*\([^;]*,\s*true\s*,)"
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
        # Only inspect classic loops with early-exit boolean flag headers (ignore method calls like !foo.empty()).
        header_flags = HEADER_EARLY_EXIT_FLAG_RE.findall(header)
        if not header_flags:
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
        # Confirm an early-exit flag mutation (matching any header flag) or break/continue exists.
        mutates_header_flag = any(re.search(rf"\b{re.escape(flag)}\s*=", body) for flag in header_flags)
        if mutates_header_flag or BODY_FLAG_SET_RE.search(body) or "continue;" in body:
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

    # 5. Planted hammer collapse sweep (gate_3:1079 pattern)
    p_hammer_1079 = """
    bool saw_collapse = false;
    for (int b = 0; b < 10 && !saw_collapse; ++b) {
        const float ang = static_cast<float>(b) * 0.42f;
        const auto hr = m_stream.strike_survey_hammer(mx, my - 0.15f, mz, dx_b, -0.82f, dz_b, true, mctrl);
        if (hr.triggered_collapse) saw_collapse = true;
    }
    """
    assert scan_source(p_hammer_1079, "planted_hammer_1079.cpp"), "Failed to reject hammer sweep (1079)"

    # 6. Planted floor collapse sweep (gate_3:3337 pattern)
    p_hammer_3337 = """
    bool floor_col = false;
    for (int b = 0; b < 10 && !floor_col; ++b) {
        const float ang = static_cast<float>(b) * 0.42f;
        const auto hr = st_rf.strike_survey_hammer(p1->hub_lx, p1->floor_ly + 1.55f, p1->hub_lz,
                                                   std::cos(ang) * 0.55f, -0.82f, std::sin(ang) * 0.55f, true, fctrl);
        if (hr.triggered_collapse) floor_col = true;
    }
    """
    assert scan_source(p_hammer_3337, "planted_hammer_3337.cpp"), "Failed to reject floor collapse sweep (3337)"

    # 7. Planted 3.34 collapse sweep (gate_3:5708 pattern)
    p_hammer_5708 = """
    bool saw_collapse = false;
    for (int b = 0; b < 10 && !saw_collapse; ++b) {
        const float ang = static_cast<float>(b) * 0.42f;
        const auto hr = st_5e.strike_survey_hammer(lx, ly - 0.15f, lz, std::cos(ang) * 0.55f, -0.82f,
                                                   std::sin(ang) * 0.55f, true, ctrl);
        if (hr.triggered_collapse) {
            saw_collapse = true;
            collapse_hr = hr;
        }
    }
    """
    assert scan_source(p_hammer_5708, "planted_hammer_5708.cpp"), "Failed to reject 3.34 collapse sweep (5708)"

    # 8. Planted chalk-blaze ray search (gate_3:2573 pattern)
    p_blaze_2573 = """
    bool blazed = false;
    for (float d = 0.5f; d <= 16.0f && !blazed; d += 0.5f) {
        if (st_d1.eval_local_sdf(sx + dx_b * d, sy, sz + dz_b * d) <= 0.0f) {
            blazed = st_d1.place_chalk_blaze(sx, sy, sz, dx_b, 0.0f, dz_b, 2u);
        }
    }
    """
    assert scan_source(p_blaze_2573, "planted_blaze_2573.cpp"), "Failed to reject chalk-blaze ray search (2573)"

    # 9. Legitimate fixed-array, entity-snapshot, tick, and fixed-target melee loops MUST pass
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
    for (int swing = 0; swing < 6 && !fauna_defeated; ++swing) {
        const auto hr = st_cb.strike_survey_hammer(ox, oy, oz, adx, ady, adz, false, fa_ctrl);
        if (hr.defeated_enemy) fauna_defeated = true;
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

    print("OK: check_test_search_loops.py self-test passed (8/8 planted search loops rejected, legitimate loops accepted).")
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
