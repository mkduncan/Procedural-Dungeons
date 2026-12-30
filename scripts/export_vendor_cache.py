#!/usr/bin/env python3
"""Check or export prebuilt Ring-1 vendor static libraries keyed by CMake's vendor fingerprint stamp."""

from __future__ import annotations

import argparse
import hashlib
import shutil
import sys
import tempfile
from pathlib import Path

VENDOR_TARGETS = (
    "islwe_vendor_zstd",
    "islwe_vendor_meshoptimizer",
    "islwe_vendor_manifold",
    "islwe_vendor_jolt",
    "islwe_vendor_recastdetour",
)

STAMP_FILENAME = "vendor_stamp.txt"
EXPECTED_STAMP_FILENAME = "vendor_expected_stamp.txt"


def compute_stamp(
    *,
    lock_file: Path,
    vendor_cmake: Path,
    root_cmake: Path,
    fingerprint: str,
) -> str:
    """Compute a deterministic SHA-256 stamp matching inputs + toolchain fingerprint."""
    parts = [
        fingerprint.strip(),
        hashlib.sha256(lock_file.read_bytes()).hexdigest(),
        hashlib.sha256(vendor_cmake.read_bytes()).hexdigest(),
        hashlib.sha256(root_cmake.read_bytes()).hexdigest(),
    ]
    return "|".join(parts)


def find_cached_lib(cache_dir: Path, target: str) -> Path | None:
    """Return path to cached static archive for target if present."""
    for name in (f"{target}.lib", f"lib{target}.a"):
        cand = cache_dir / name
        if cand.is_file() and cand.stat().st_size > 0:
            return cand
    return None


def find_built_lib(build_dir: Path, target: str) -> Path | None:
    """Locate built static archive for target under <build_dir>/third_party/."""
    tp = build_dir / "third_party"
    if not tp.is_dir():
        return None
    names = (f"{target}.lib", f"lib{target}.a")
    for name in names:
        direct = tp / name
        if direct.is_file() and direct.stat().st_size > 0:
            return direct
    for name in names:
        matches = sorted(p for p in tp.rglob(name) if p.is_file() and p.stat().st_size > 0)
        if matches:
            return matches[0]
    return None


def check_cache(cache_dir: Path, expected_stamp: str) -> tuple[bool, str]:
    stamp_path = cache_dir / STAMP_FILENAME
    if not stamp_path.is_file():
        return False, f"missing {stamp_path}"
    actual = stamp_path.read_text(encoding="utf-8").strip()
    if actual != expected_stamp.strip():
        return False, f"stamp mismatch (cached={actual[:48]!r} != expected={expected_stamp.strip()[:48]!r})"
    missing = [t for t in VENDOR_TARGETS if find_cached_lib(cache_dir, t) is None]
    if missing:
        return False, f"missing cached libraries: {', '.join(missing)}"
    return True, f"cache hit ({len(VENDOR_TARGETS)} libraries match stamp)"


def export_cache(build_dir: Path, cache_dir: Path, stamp_override: str = "") -> tuple[bool, str]:
    expected_path = build_dir / "third_party" / EXPECTED_STAMP_FILENAME
    if stamp_override.strip():
        expected_stamp = stamp_override.strip()
    elif expected_path.is_file():
        expected_stamp = expected_path.read_text(encoding="utf-8").strip()
    else:
        return True, f"no {expected_path} (prebuilt cache was already used during configure)"

    ok, _ = check_cache(cache_dir, expected_stamp)
    if ok:
        return True, "vendor cache already up to date"

    built: list[tuple[str, Path]] = []
    missing: list[str] = []
    for t in VENDOR_TARGETS:
        p = find_built_lib(build_dir, t)
        if p is None:
            missing.append(t)
        else:
            built.append((t, p))
    if missing:
        return False, f"missing built vendor libraries under {build_dir / 'third_party'}: {', '.join(missing)}"

    cache_dir.mkdir(parents=True, exist_ok=True)
    # Remove stale archives of the opposite naming convention before exporting.
    for t in VENDOR_TARGETS:
        for name in (f"{t}.lib", f"lib{t}.a"):
            old = cache_dir / name
            if old.exists():
                old.unlink()

    for _, src in built:
        dst = cache_dir / src.name
        tmp = cache_dir / f".{src.name}.tmp"
        shutil.copy2(src, tmp)
        tmp.replace(dst)

    stamp_tmp = cache_dir / f".{STAMP_FILENAME}.tmp"
    stamp_tmp.write_text(expected_stamp + "\n", encoding="utf-8", newline="\n")
    stamp_tmp.replace(cache_dir / STAMP_FILENAME)
    return True, f"exported {len(built)} vendor libraries to {cache_dir}"


def run_self_test() -> int:
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        build_dir = root / "build"
        tp_dir = build_dir / "third_party"
        tp_dir.mkdir(parents=True)
        cache_dir = root / "cache"

        stamp = "GCC|14|Determinism|abc123"
        (tp_dir / EXPECTED_STAMP_FILENAME).write_text(stamp + "\n", encoding="utf-8", newline="\n")

        # Missing libs -> export fails
        ok, msg = export_cache(build_dir, cache_dir)
        assert not ok and "missing built vendor libraries" in msg, (ok, msg)

        # Populate all archives (POSIX style) and export
        for t in VENDOR_TARGETS:
            (tp_dir / f"lib{t}.a").write_bytes(b"!<arch>\n" + t.encode("ascii"))
        ok, msg = export_cache(build_dir, cache_dir)
        assert ok and f"exported {len(VENDOR_TARGETS)} " in msg, (ok, msg)

        # Check succeeds with matching stamp
        ok, _ = check_cache(cache_dir, stamp)
        assert ok

        # Check fails with mismatched stamp
        ok, msg = check_cache(cache_dir, "CLANG|18|Determinism|xyz999")
        assert not ok and "stamp mismatch" in msg, (ok, msg)

        # Check fails if one archive is removed
        (cache_dir / f"lib{VENDOR_TARGETS[0]}.a").unlink()
        ok, msg = check_cache(cache_dir, stamp)
        assert not ok and VENDOR_TARGETS[0] in msg, (ok, msg)

        # No expected stamp file (prebuilt cache was already used) -> export is a no-op success
        (tp_dir / EXPECTED_STAMP_FILENAME).unlink()
        ok, msg = export_cache(build_dir, cache_dir)
        assert ok and "already used" in msg, (ok, msg)

        # compute_stamp reacts to file changes
        lock = root / "lock.toml"
        vcm = root / "v.cmake"
        rcm = root / "CMakeLists.txt"
        lock.write_text("a=1\n", encoding="utf-8")
        vcm.write_text("b=1\n", encoding="utf-8")
        rcm.write_text("c=1\n", encoding="utf-8")
        s1 = compute_stamp(lock_file=lock, vendor_cmake=vcm, root_cmake=rcm, fingerprint="fp")
        lock.write_text("a=2\n", encoding="utf-8")
        s2 = compute_stamp(lock_file=lock, vendor_cmake=vcm, root_cmake=rcm, fingerprint="fp")
        assert s1 != s2

    print("OK: export_vendor_cache.py --self-test passed (export, hit, stamp-mismatch, missing-lib, noop).")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--check", action="store_true", help="Verify cache-dir matches expected stamp and holds all libs")
    ap.add_argument("--export", action="store_true", help="Export built vendor libs from build-dir to cache-dir")
    ap.add_argument("--build-dir", type=Path, default=None)
    ap.add_argument("--cache-dir", type=Path, default=None)
    ap.add_argument("--expected-stamp", default="")
    ap.add_argument("--expected-stamp-file", type=Path, default=None)
    ap.add_argument("--lock-file", type=Path, default=Path("third_party/third_party.lock.toml"))
    ap.add_argument("--vendor-cmake", type=Path, default=Path("third_party/CMakeLists.txt"))
    ap.add_argument("--root-cmake", type=Path, default=Path("CMakeLists.txt"))
    ap.add_argument("--fingerprint", default="")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()
    if args.check:
        if args.cache_dir is None:
            ap.error("--cache-dir is required with --check")
        if args.expected_stamp:
            stamp = args.expected_stamp
        elif args.expected_stamp_file is not None:
            stamp = args.expected_stamp_file.read_text(encoding="utf-8").strip()
        elif args.fingerprint:
            stamp = compute_stamp(
                lock_file=args.lock_file,
                vendor_cmake=args.vendor_cmake,
                root_cmake=args.root_cmake,
                fingerprint=args.fingerprint,
            )
        else:
            ap.error("Provide --expected-stamp, --expected-stamp-file, or --fingerprint with --check")
        ok, msg = check_cache(args.cache_dir, stamp)
        print(("OK: " if ok else "MISS: ") + msg)
        return 0 if ok else 1
    if args.export:
        if args.build_dir is None or args.cache_dir is None:
            ap.error("--build-dir and --cache-dir are required with --export")
        ok, msg = export_cache(args.build_dir, args.cache_dir, stamp_override=args.expected_stamp)
        print(("OK: " if ok else "ERROR: ") + msg, file=sys.stdout if ok else sys.stderr)
        return 0 if ok else 1
    ap.error("Specify one of --check, --export, or --self-test")
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
