#!/usr/bin/env python3
"""Generate build_manifest.json at configure time from CMake metadata and third_party.lock.toml (§2.3.1)."""

from __future__ import annotations

import argparse
import json
import pathlib
import sys
import tomllib


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo-root", type=pathlib.Path, required=True)
    ap.add_argument("--out", type=pathlib.Path, required=True)
    ap.add_argument("--engine-version", required=True)
    ap.add_argument("--build-config", required=True)
    ap.add_argument("--compiler-id", required=True)
    ap.add_argument("--compiler-version", required=True)
    ap.add_argument("--target-arch", required=True)
    ap.add_argument("--headless-only", action="store_true")
    ap.add_argument("--shader-compiler-name", default="")
    ap.add_argument("--shader-compiler-version", default="")
    args = ap.parse_args()

    lock_path = args.repo_root / "third_party" / "third_party.lock.toml"
    lock_data = tomllib.loads(lock_path.read_text(encoding="utf-8"))

    manifest = {
        "spec_id": "ISLWE-MONO-SPEC-3.0",
        "spec_version": "3.0.21",
        "engine_version": args.engine_version,
        "maturity_stage": "SpecificationClosed",
        "build_config": args.build_config or "MultiConfig",
        "compiler_id": args.compiler_id,
        "compiler_version": args.compiler_version,
        "target_arch": args.target_arch,
        "headless_only": bool(args.headless_only),
        "shader_compiler": {
            "name": args.shader_compiler_name or "none-headless",
            "version": args.shader_compiler_version or "none",
            "linked_at_runtime": False,
        },
        "dependencies": [
            {
                "name": d["name"],
                "upstream_version": d["upstream_version"],
                "spdx_license": d["spdx_license"],
                "git_commit_sha1_40": d["git_commit_sha1_40"],
                "adapter_owner": d["adapter_owner"],
                "source_tree_blake3_256": d["source_tree_blake3_256"],
            }
            for d in lock_data.get("dependency", [])
        ],
        "build_tools": [
            {
                "name": t["name"],
                "platform": t["platform"],
                "version_string": t["version_string"],
                "sdk_or_package_version": t["sdk_or_package_version"],
                "binary_or_installer_sha256": t["binary_or_installer_sha256"],
                "linked_at_runtime": bool(t["linked_at_runtime"]),
            }
            for t in lock_data.get("build_tool", [])
        ],
    }

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8", newline="\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
