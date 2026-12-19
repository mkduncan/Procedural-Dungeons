#!/usr/bin/env python3
"""Verify a budget/benchmark JSON report produced by islwe_game or islwe_bench.

Fails non-zero if the JSON cannot be parsed, if `ok` is not strictly boolean
`true`, or if any `--expect key=value` assertion does not match.
Run with `--self-test` to verify failing inputs are rejected.
"""
from __future__ import annotations

import argparse
import json
import sys
import tempfile
from pathlib import Path


def check_budget_file(path: Path, expects: list[tuple[str, str]] | None = None) -> tuple[bool, str]:
    try:
        raw = path.read_text(encoding="utf-8")
    except OSError as exc:
        return False, f"cannot read {path}: {exc}"
    data = None
    for line in raw.splitlines():
        s = line.strip()
        if s.startswith("{") and s.endswith("}"):
            try:
                cand = json.loads(s)
                if isinstance(cand, dict) and "ok" in cand:
                    data = cand
                    break
            except json.JSONDecodeError:
                pass
    if data is None:
        try:
            cand = json.loads(raw)
            if isinstance(cand, dict) and "ok" in cand:
                data = cand
        except json.JSONDecodeError as exc:
            return False, f"invalid JSON in {path}: {exc}"
    if data is None:
        return False, f"no JSON object with 'ok' field found in {path}"
    if data.get("ok") is not True:
        return False, f"budget gate FAILED in {path}: ok={data.get('ok')!r} payload={json.dumps(data, sort_keys=True)}"
    for key, want in (expects or []):
        got = str(data.get(key))
        if got != want:
            return False, f"budget field mismatch in {path}: {key}={got!r}, expected {want!r}"
    return True, f"OK: {path} (ok=true, mode={data.get('mode', 'bench')}, sim_tick_avg_us={data.get('sim_tick_avg_us')}, chunk_lod0_mesh_us={data.get('chunk_lod0_mesh_us')})"


def run_self_test() -> int:
    with tempfile.TemporaryDirectory() as td:
        d = Path(td)
        p_ok = d / "ok.json"
        p_ok.write_text('{"mode":"verify-budgets","ok":true,"hardware_tier":"A0","quality_tier":"Low","sim_tick_avg_us":310}\n', encoding="utf-8")
        ok, msg = check_budget_file(p_ok, [("hardware_tier", "A0"), ("quality_tier", "Low")])
        assert ok, f"expected pass, got: {msg}"

        p_fail = d / "fail.json"
        p_fail.write_text('{"mode":"verify-budgets","ok":false,"sim_tick_avg_us":4762,"sim_budget_us":4000}\n', encoding="utf-8")
        ok, _ = check_budget_file(p_fail)
        assert not ok, "expected fail on ok=false"

        p_str = d / "str.json"
        p_str.write_text('{"ok":"true"}\n', encoding="utf-8")
        ok, _ = check_budget_file(p_str)
        assert not ok, "expected fail on string ok='true'"

        p_miss = d / "miss.json"
        p_miss.write_text('{"sim_tick_avg_us":100}\n', encoding="utf-8")
        ok, _ = check_budget_file(p_miss)
        assert not ok, "expected fail on missing ok field"

        p_bad = d / "bad.json"
        p_bad.write_text('{not json\n', encoding="utf-8")
        ok, _ = check_budget_file(p_bad)
        assert not ok, "expected fail on invalid JSON"

        ok, _ = check_budget_file(p_ok, [("hardware_tier", "A1")])
        assert not ok, "expected fail on mismatched --expect"

        ok, _ = check_budget_file(d / "nonexistent.json")
        assert not ok, "expected fail on missing file"

    print("OK: check_budget_json.py --self-test passed (1 positive, 6 negative checks).")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("json_file", nargs="?", type=Path, help="Path to budget/bench JSON file")
    ap.add_argument("--expect", action="append", default=[], help="Assert top-level field equals value (key=value)")
    ap.add_argument("--self-test", action="store_true", help="Run built-in self-test with failing inputs")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()
    if args.json_file is None:
        ap.error("json_file is required unless --self-test is passed")
    expects: list[tuple[str, str]] = []
    for item in args.expect:
        if "=" not in item:
            ap.error(f"--expect must be key=value, got {item!r}")
        k, v = item.split("=", 1)
        expects.append((k, v))
    ok, msg = check_budget_file(args.json_file, expects)
    print(msg, file=(sys.stdout if ok else sys.stderr))
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
