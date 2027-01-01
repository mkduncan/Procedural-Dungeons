#!/usr/bin/env python3
"""Run every check that needs no build: before each push, and in CI's format-and-tidy job (--ci).

  python scripts/prepush.py                          before a push
  python scripts/prepush.py --push                   check, syntax-check changed C++ files, and push if all pass
  python scripts/prepush.py --test-log <file>        the same, after tests changed (<file>: output of islwe_tests)

The checks run side by side; only failures print their output.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import os
import re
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
    "verify_packaged_main_menu.py --self-test",
    "verify_packaged_graphics_settings.py --self-test",
    "verify_packaged_first_steps.py --self-test",
    "verify_packaged_start_options.py --self-test",
    "verify_packaged_wounds_stay.py --self-test",
    "walk_report.py --self-test",
    "walk_page.py check",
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


def default_clang_format() -> str | None:
    if os.name == "nt":
        local_app = os.environ.get("LOCALAPPDATA", "")
        if local_app:
            cf18 = Path(local_app) / "islwe_cf18_venv" / "Scripts" / "clang-format.exe"
            if cf18.is_file():
                return str(cf18)
    return None


def project_version() -> tuple[str, str, str]:
    cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    m = re.search(r"project\(ISLWE\s+VERSION\s+(\d+)\.(\d+)\.(\d+)", cmake)
    if not m:
        raise RuntimeError("Could not parse project(ISLWE VERSION ...) from CMakeLists.txt")
    return m.group(1), m.group(2), m.group(3)


def wait_for_no_other_compilers() -> None:
    if os.name != "nt":
        return
    watched = {"cl.exe", "clang-cl.exe", "dotnet.exe", "testhost.exe", "ninja.exe"}
    for _ in range(60):
        res = subprocess.run(["tasklist", "/FO", "CSV", "/NH"], capture_output=True, text=True, check=False)
        running = set()
        for line in res.stdout.splitlines():
            parts = line.split(",")
            if parts:
                name = parts[0].strip().strip('"').lower()
                if name in watched:
                    running.add(name)
        if not running:
            return
        print(f"Waiting for active local build/test process(es): {', '.join(sorted(running))}", flush=True)
        time.sleep(2.0)


def changed_cpp_files() -> list[str]:
    base = git_lines("merge-base", "HEAD", "origin/main")[0]
    files = set(git_lines("diff", "--name-only", base))
    files.update(git_lines("diff", "--name-only"))
    files.update(git_lines("diff", "--name-only", "--cached"))
    out: list[str] = []
    for rel in sorted(files):
        if not rel.endswith(".cpp"):
            continue
        if not rel.startswith(("libs/", "apps/", "tests/", "tools/")):
            continue
        if (ROOT / rel).is_file():
            out.append(rel)
    return out


def cpp_include_flags(for_wsl: bool) -> list[str]:
    inc_dirs = [
        "libs/L0_core/include",
        "libs/L1_math/include",
        "libs/L1_config/include",
        "libs/L2_geometry/include",
        "libs/L3_world/include",
        "libs/L4_generation/include",
        "libs/L4_physics/include",
        "libs/L4_navigation/include",
        "libs/L4_persistence/include",
        "libs/L5_simulation/include",
        "libs/L5_media/include",
        "libs/L6_audio/include",
        "libs/L6_text/include",
        "libs/L6_platform/include",
        "libs/L6_release_support/include",
        "libs/L7_render_vk/include",
        "libs/L7_render_vk/types_include",
        "libs/L7_render_vk/hud_include",
        "libs/L7_tools_common/include",
        "libs/L7_tools_common/debug_deck_include",
        "libs/L8_runtime/include",
        "apps/islwe_game",
        "apps/islwe_editor",
        "apps/islwe_showcase",
        "tests/islwe_tests",
        "build/determinism/generated_tables",
        "third_party/vendor/zstd/lib",
        "third_party/vendor/meshoptimizer/src",
        "third_party/vendor/manifold/include",
        "third_party/vendor/jolt",
        "third_party/vendor/RecastDetour/Recast/Include",
    ]
    flags: list[str] = []
    for rel in inc_dirs:
        if (ROOT / rel).is_dir():
            flags.append(f"-I{rel}" if for_wsl else f"/I{ROOT / rel}")
    return flags


def file_needs_vulkan_or_win32(rel: str) -> bool:
    if rel.startswith(("libs/L7_render_vk/src/", "libs/L6_platform/src/", "apps/islwe_game/", "apps/islwe_editor/")):
        return True
    if rel.endswith("gate_8_vulkan_renders.cpp"):
        return True
    return False


def run_syntax_checks(compiler: str) -> list[str]:
    cpp_files = changed_cpp_files()
    if not cpp_files:
        print("OK: no changed C++ translation units to syntax-check.")
        return []

    major, minor, patch = project_version()
    ver_str = f"{major}.{minor}.{patch}"
    wsl_bin = shutil.which("wsl")
    clang_cl_default = Path(r"C:\Program Files\LLVM\bin\clang-cl.exe")
    clang_cl = str(clang_cl_default) if clang_cl_default.is_file() else shutil.which("clang-cl")

    use_wsl = compiler == "wsl-g++" or (compiler == "auto" and wsl_bin is not None)
    if compiler == "wsl-g++" and not wsl_bin:
        return ["syntax-check: wsl not found"]
    if compiler == "clang-cl" and not clang_cl:
        return ["syntax-check: clang-cl not found"]
    if not use_wsl and not clang_cl:
        return ["syntax-check: neither WSL g++ nor clang-cl.exe found"]

    failed: list[str] = []
    checked = 0
    skipped: list[str] = []
    wsl_incs = cpp_include_flags(for_wsl=True)
    cl_incs = cpp_include_flags(for_wsl=False)

    for rel in cpp_files:
        wait_for_no_other_compilers()
        if use_wsl and not file_needs_vulkan_or_win32(rel):
            cmd = [
                wsl_bin,
                "-e",
                "g++",
                "-std=c++23",
                "-fsyntax-only",
                "-Wall",
                "-Wextra",
                "-Werror",
                f"-DISLWE_VERSION_MAJOR={major}",
                f"-DISLWE_VERSION_MINOR={minor}",
                f"-DISLWE_VERSION_PATCH={patch}",
                f'-DISLWE_VERSION_STRING="{ver_str}"',
                "-DISLWE_BUILD_DETERMINISM=1",
                '-DISLWE_TEST_REF_DIR="references"',
                '-DISLWE_TEST_FIXTURES_DIR="fixtures"',
                *wsl_incs,
                rel,
            ]
            label = f"g++ -fsyntax-only {rel}"
        elif clang_cl:
            vk_sdk = os.environ.get("VULKAN_SDK", "")
            extra_incs = [f"/I{Path(vk_sdk) / 'Include'}"] if vk_sdk and (Path(vk_sdk) / "Include").is_dir() else []
            cmd = [
                clang_cl,
                "/Zs",
                "/nologo",
                "/TP",
                "/std:c++latest",
                "/utf-8",
                "/EHsc",
                "/W4",
                "/WX",
                f"/DISLWE_VERSION_MAJOR={major}",
                f"/DISLWE_VERSION_MINOR={minor}",
                f"/DISLWE_VERSION_PATCH={patch}",
                f'/DISLWE_VERSION_STRING="{ver_str}"',
                "/DISLWE_BUILD_DETERMINISM=1",
                '/DISLWE_TEST_REF_DIR="references"',
                '/DISLWE_TEST_FIXTURES_DIR="fixtures"',
                "/DNOMINMAX",
                "/DWIN32_LEAN_AND_MEAN",
                "/D_CRT_SECURE_NO_WARNINGS",
                *cl_incs,
                *extra_incs,
                str(ROOT / rel),
            ]
            label = f"clang-cl /Zs {rel}"
        else:
            skipped.append(rel)
            continue

        code, out, seconds = run(cmd)
        checked += 1
        if code != 0:
            failed.append(label)
            lines = out.rstrip().splitlines()
            tail = "\n".join(lines[-40:])
            print(f"FAIL {label} (exit {code}, {seconds:.1f} s)\n{tail}\n", flush=True)
        else:
            print(f"OK {label} ({seconds:.1f} s)", flush=True)

    if skipped:
        print(f"NOTE: skipped platform-specific syntax check for: {', '.join(skipped)}", flush=True)
    if not failed:
        print(f"OK: syntax-checked {checked} changed C++ file(s).")
    return failed


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ci", action="store_true", help="skip what other CI steps do: clang-format and the test counts")
    ap.add_argument("--clang-format", default=None, help="clang-format binary (default: cf18 venv on Windows, else PATH)")
    ap.add_argument("--test-log", type=Path, default=None, help="output of islwe_tests, to compare the README's counts")
    ap.add_argument(
        "--pending-ci-counts",
        action="store_true",
        help="allow pushing new test changes before CI has produced a test log (draft branches only)",
    )
    ap.add_argument("--syntax-check", action="store_true", help="syntax-check changed C++ files with a second compiler")
    ap.add_argument(
        "--compiler",
        choices=("auto", "wsl-g++", "clang-cl"),
        default="auto",
        help="second compiler for --syntax-check / --push",
    )
    ap.add_argument("--push", action="store_true", help="run all checks + C++ syntax check, and git push if all pass")
    args = ap.parse_args()

    if args.push:
        branch = git_lines("rev-parse", "--abbrev-ref", "HEAD")[0].strip()
        if branch in ("main", "HEAD"):
            print(f"FAIL: refusing --push from branch {branch!r}.", file=sys.stderr)
            return 1
        dirty = subprocess.run(["git", "diff", "--quiet"], cwd=ROOT, check=False).returncode != 0
        staged = subprocess.run(["git", "diff", "--cached", "--quiet"], cwd=ROOT, check=False).returncode != 0
        if dirty or staged:
            print("FAIL: uncommitted tracked changes present; commit before --push.", file=sys.stderr)
            return 1

    bash = find_bash()
    checks = [(c, [sys.executable, *(["scripts/" + c.split()[0]] + c.split()[1:])]) for c in SCRIPT_CHECKS]
    checks.append(("VerifyLayering.cmake", ["cmake", "-DISLWE_TEST_LAYERING_NEGATIVE=ON", "-P", "cmake/VerifyLayering.cmake"]))
    checks.append(("apt_install_resilient.sh --self-test", [bash, "scripts/apt_install_resilient.sh", "--self-test"]))
    checks += syntax_checks(bash)

    failed: list[str] = []
    if not args.ci:
        cf = args.clang_format or default_clang_format()
        fmt = [sys.executable, "scripts/check_format.py"]
        checks.append(("check_format.py", fmt + (["--clang-format", cf] if cf else [])))
        if args.test_log:
            counts = [sys.executable, "scripts/verify_doc_counts.py", "--test-log", str(args.test_log.resolve())]
            checks.append(("verify_doc_counts.py --test-log", counts))
        elif tests_changed() and not args.pending_ci_counts:
            print(
                "FAIL tests/islwe_tests changed: pass CI islwe_tests output with --test-log "
                "(or --pending-ci-counts on a draft before CI runs)."
            )
            failed.append("test counts")

    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        futures = {pool.submit(run, cmd): name for name, cmd in checks}
        for fut in concurrent.futures.as_completed(futures):
            code, out, seconds = fut.result()
            if code != 0:
                failed.append(futures[fut])
                print(f"FAIL {futures[fut]} (exit {code}, {seconds:.1f} s)\n{out.rstrip()}\n", flush=True)

    if not args.ci and (args.syntax_check or args.push) and not failed:
        failed.extend(run_syntax_checks(args.compiler))

    if failed:
        print(f"FAIL: {len(failed)} check(s) failed: {', '.join(sorted(failed))}")
        return 1
    print(f"OK: all {len(checks)} checks passed.")
    if args.push:
        code, out, seconds = run(["git", "push", "-u", "origin", "HEAD"])
        if code != 0:
            print(f"FAIL git push (exit {code}, {seconds:.1f} s)\n{out.rstrip()}", flush=True)
            return code
        print(out.rstrip(), flush=True)
        print(f"OK: pushed HEAD ({seconds:.1f} s).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
