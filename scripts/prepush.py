#!/usr/bin/env python3
"""Run every check that needs no build: before each push, and in CI's format-and-tidy job (--ci).

  python scripts/prepush.py                          before a push
  python scripts/prepush.py --test-log <file>        the same, after tests changed (<file>: output of islwe_tests)

The checks run side by side; only failures print their output.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

SCRIPT_CHECKS = (
    "verify_dependency_lock.py --self-test",
    "check_hygiene_and_determinism.py --self-test",
    "extract_release_notes.py --self-test",
    "extract_release_notes.py --check-backticks CHANGELOG.md",
    "verify_release_gate.py --self-test",
    "verify_packaged_launch.py --self-test",
    "verify_packaged_walk_perf.py --self-test",
    "verify_win32_sendinput_camera.py --self-test",
    "verify_linux_loopback_playtest.py --self-test",
    "compare_play_loop_bench.py --self-test",
    "check_test_search_loops.py --self-test",
    "check_test_search_loops.py",
    "verify_doc_counts.py --self-test",
    "verify_doc_counts.py",
    "sync_spec.py --check",
    "check_ci_apt_resilience.py --self-test",
    "check_ci_apt_resilience.py --check",
    "ci_tree_dedup.py --self-test",
    "export_vendor_cache.py --self-test",
    "check_ci_budget.py --self-test",
    "check_ci_budget.py --check",
    "verify_live_play_determinism.py --self-test",
    "verify_packaged_low_tier_sharpness.py --self-test",
    "verify_packaged_startup_time.py --self-test",
    "verify_packaged_autosave_continue.py --self-test",
    "verify_packaged_quit_save.py --self-test",
    "verify_packaged_expeditions.py --self-test",
    "verify_packaged_graphics_settings.py --self-test",
    "verify_packaged_first_steps.py --self-test",
    "verify_packaged_start_options.py --self-test",
)

PS_PARSE = (
    "$e = $null; [void][System.Management.Automation.Language.Parser]::ParseFile($args[0], [ref]$null, [ref]$e); "
    "$e | ForEach-Object { $_.ToString() }; exit $e.Count"
)


def run(cmd: list[str]) -> tuple[int, str, float]:
    start = time.monotonic()
    env = {**os.environ, "PYTHONUTF8": "1"}
    res = subprocess.run(cmd, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=False)
    return res.returncode, res.stdout.decode("utf-8", "replace"), time.monotonic() - start


def git_lines(*args: str) -> list[str]:
    return subprocess.check_output(["git", *args], cwd=ROOT, text=True, encoding="utf-8").splitlines()


def find_bash() -> str:
    """Git's own bash on Windows: the first one on PATH may be WSL's, which cannot open Windows paths."""
    if os.name == "nt":
        candidate = Path(git_lines("--exec-path")[0]).parents[2] / "bin" / "bash.exe"
        if candidate.is_file():
            return str(candidate)
    return shutil.which("bash") or "bash"


def syntax_checks(bash: str) -> list[tuple[str, list[str]]]:
    checks: list[tuple[str, list[str]]] = []
    pwsh = shutil.which("pwsh") or shutil.which("powershell")
    for rel in git_lines("ls-files", "scripts"):
        if rel.endswith(".sh"):
            checks.append((f"syntax {rel}", [bash, "-n", rel]))
        elif rel.endswith(".ps1") and pwsh:
            checks.append((f"syntax {rel}", [pwsh, "-NoProfile", "-Command", f"& {{ {PS_PARSE} }} '{ROOT / rel}'"]))
        elif rel.endswith(".py"):
            code = "import sys; compile(open(sys.argv[1], encoding='utf-8').read(), sys.argv[1], 'exec')"
            checks.append((f"syntax {rel}", [sys.executable, "-c", code, rel]))
    return checks


def tests_changed() -> bool:
    base = git_lines("merge-base", "HEAD", "origin/main")[0]
    return any(p.startswith("tests/islwe_tests/") for p in git_lines("diff", "--name-only", base))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ci", action="store_true", help="skip what other CI steps do: clang-format and the test counts")
    ap.add_argument("--clang-format", default=None, help="clang-format binary (default: the one on PATH)")
    ap.add_argument("--test-log", type=Path, default=None, help="output of islwe_tests, to compare the README's counts")
    args = ap.parse_args()

    bash = find_bash()
    checks = [(c, [sys.executable, *(["scripts/" + c.split()[0]] + c.split()[1:])]) for c in SCRIPT_CHECKS]
    checks.append(("VerifyLayering.cmake", ["cmake", "-DISLWE_TEST_LAYERING_NEGATIVE=ON", "-P", "cmake/VerifyLayering.cmake"]))
    checks.append(("apt_install_resilient.sh --self-test", [bash, "scripts/apt_install_resilient.sh", "--self-test"]))
    checks += syntax_checks(bash)

    failed: list[str] = []
    if not args.ci:
        fmt = [sys.executable, "scripts/check_format.py"]
        checks.append(("check_format.py", fmt + (["--clang-format", args.clang_format] if args.clang_format else [])))
        if args.test_log:
            counts = [sys.executable, "scripts/verify_doc_counts.py", "--test-log", str(args.test_log.resolve())]
            checks.append(("verify_doc_counts.py --test-log", counts))
        elif tests_changed():
            print("FAIL tests/islwe_tests changed: run islwe_tests, and pass its output with --test-log.")
            failed.append("test counts")

    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        futures = {pool.submit(run, cmd): name for name, cmd in checks}
        for fut in concurrent.futures.as_completed(futures):
            code, out, seconds = fut.result()
            if code != 0:
                failed.append(futures[fut])
                print(f"FAIL {futures[fut]} (exit {code}, {seconds:.1f} s)\n{out.rstrip()}\n", flush=True)

    if failed:
        print(f"FAIL: {len(failed)} check(s) failed: {', '.join(sorted(failed))}")
        return 1
    print(f"OK: all {len(checks)} checks passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
