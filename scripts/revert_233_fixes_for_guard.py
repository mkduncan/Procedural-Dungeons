#!/usr/bin/env python3
"""Temporarily revert the v2.3.3 production fixes on top of V3+ code for CI guard verification.

Used by the `verify-233-regressions` CI job (and local pre-commit checks) to prove
that Gate 3 regression tests 3.27[AB] and 3.28[ABC] still catch the bugs fixed in
commit b3eb0b2 without overwriting post-2.3.3 schema/API migrations.
"""

from pathlib import Path
import sys


ROOT = Path(__file__).resolve().parent.parent


def replace_exact(rel_path: str, old: str, new: str) -> None:
    path = ROOT / rel_path
    text = path.read_text(encoding="utf-8")
    count = text.count(old)
    if count != 1:
        raise RuntimeError(f"{rel_path}: expected 1 occurrence of target snippet, found {count}")
    updated = text.replace(old, new, 1)
    path.write_bytes(updated.encode("utf-8"))


def main() -> int:
    # 1. Revert ChunkPlan LRU tie-break / inner-shell protection (3.27)
    replace_exact(
        "libs/L8_runtime/src/infinite_world_meshing.cpp",
        """            if (r <= 1) continue;
            const std::uint64_t seq = plan_seq_of(it->first);
            if (victim == plans_.end() || r > victim_r || (r == victim_r && seq < victim_seq)) {
                victim = it;
                victim_r = r;
                victim_seq = seq;
            }""",
        """            if (victim == plans_.end()) {
                victim = it;
                victim_r = r;
                (void)plan_seq_of(it->first);
                (void)victim_seq;
            }""",
    )

    # 2. Revert step_living_entities r_home <= 1 active scope limit (3.27)
    replace_exact(
        "libs/L8_runtime/src/infinite_world_entities.cpp",
        "        if (r_home > 1) continue;",
        "        if (r_home > 4) continue;",
    )

    # 3. Revert mining reach cap and overhead-only rockfall damage guard (3.28)
    replace_exact(
        "libs/L8_runtime/src/infinite_world_interactions.cpp",
        "    if (excavate_rock && first_hit_t > kExcavateReachM) {",
        "    if (false && excavate_rock && first_hit_t > kExcavateReachM) {",
    )
    replace_exact(
        "libs/L8_runtime/src/infinite_world_interactions.cpp",
        """            const bool hit_by_overhead_rockfall =
                is_ceiling_strike && (breakout_world_y_mm > player_mm.y + 150LL) && (horiz_dist_m < 1.25f);""",
        """            (void)is_ceiling_strike;
            (void)breakout_world_y_mm;
            const bool hit_by_overhead_rockfall = true;""",
    )

    print("OK: reverted v2.3.3 ChunkPlan LRU, entity halo, mining reach, and rockfall guards.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
