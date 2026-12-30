#!/usr/bin/env python3
"""Verify doc assertion counts, § citations, 5 specification/code catalogs, version sync, and truthfulness rules."""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
import tomllib
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from sync_spec import active_spec_path, parse_spec_headings, verify_spec_citations  # noqa: E402

GATE_LINE_RE = re.compile(
    r"->\s+Gate\s+(\d+)\s+\([^)]+\):\s+(\d+)/(\d+)\s+assertions passed"
    r"(?:\s+across\s+(\d+)\s+distinct check sites)?\s+\((\d+)\s+failures\)"
)
TOTAL_LINE_RE = re.compile(
    r"ISLWE Verification Suite:\s+(\d+)/(\d+)\s+assertions passed"
    r"(?:\s+across\s+(\d+)\s+distinct check sites)?\s+\((\d+)\s+failures\)"
)

BANNED_PHRASES = [
    ("hardware gpus in ci", "CI runs Mesa Lavapipe software Vulkan 1.3"),
    ("complete 20-part", "Physical Linux desktop/audio/gamepad auditioning remains outside automated CI"),
    ("cryptographically signed", "Replays use unkeyed BLAKE3 checksums, not signatures"),
    ("blake3-signed", "Replays use unkeyed BLAKE3 checksums, not signatures"),
    ("signed session replay", "Replays use unkeyed BLAKE3 checksums, not signatures"),
    ("signed replay", "Replays use unkeyed BLAKE3 checksums, not signatures"),
    ("clean-room", "Avoid unverified clean-room claims"),
    ("420+", "Use exact Klatt lexicon entry count verified from voice_klatt.cpp"),
    ("zero third-party c/c++", "Align dependency claim with README: Ring-0 kernel + pinned Ring-1 third_party.lock.toml"),
    ("zero external third-party c/c++", "Align dependency claim with README: Ring-0 kernel + pinned Ring-1 third_party.lock.toml"),
    ("author-curated", "Klatt lexicon provenance is unconfirmed; use 'provenance unconfirmed'"),
    ("clearing 60 fps on integrated graphics", "Static-scene GPU timestamp is not 60 FPS gameplay"),
    ("clearing `60 fps` on igpu", "Static-scene GPU timestamp is not 60 FPS gameplay"),
    ("60+ fps` on integrated gpus", "Static-scene GPU timestamp is not 60 FPS gameplay"),
    ("57.3 ms", "Contradicted by local ci_benchmarks.json (117-149 ms, ok=false)"),
    ("complete uax #9", "Do not claim complete UAX #9 until full X1-X10 + isolates + conformance vectors are verified"),
]


def find_repo_file(repo_root: Path, candidates: tuple[str, ...]) -> Path:
    for rel in candidates:
        p = repo_root / rel
        if p.is_file():
            return p
    raise RuntimeError(f"Could not locate any of: {', '.join(candidates)}")


def count_klatt_lexicon_entries(repo_root: Path) -> int:
    path = find_repo_file(
        repo_root,
        ("islwe_media/src/voice_klatt.cpp", "libs/L5_media/src/voice_klatt.cpp"),
    )
    src = path.read_text(encoding="utf-8")
    m = re.search(r"static constexpr std::array<LexEntry,\s*(\d+)>\s*k(?:Klatt)?Lex(?:icon)?\s*=", src)
    if m:
        return int(m.group(1))
    start = src.find("kKlattLexicon")
    if start < 0:
        start = src.find("kLex")
    if start < 0:
        raise RuntimeError(f"Could not locate kKlattLexicon/kLex table in {path}")
    brace = src.find("{", start)
    end = src.find("};", brace)
    if brace < 0 or end < 0:
        raise RuntimeError(f"Could not parse kLex array bounds in {path}")
    block = src[brace:end]
    return len(re.findall(r'\{\s*"[a-z\'-]+"\s*,', block))


def _parse_code_asset_recipes(repo_root: Path) -> list[tuple[str, str]]:
    path = find_repo_file(
        repo_root,
        ("islwe_media/src/geometry_assets.cpp", "libs/L5_media/src/geometry_assets.cpp"),
    )
    src = path.read_text(encoding="utf-8")
    start = src.find("canonical_subject_recipes()")
    if start < 0:
        raise RuntimeError(f"Could not locate canonical_subject_recipes() in {path}")
    brace = src.find("kRecipes = {", start)
    end = src.find("};", brace)
    if brace < 0 or end < 0:
        raise RuntimeError(f"Could not parse kRecipes table in {path}")
    block = src[brace:end]
    return re.findall(r'\{\s*AssetFamily::(\w+)\s*,\s*"([^"]*)"', block)


def count_part13_recipes(repo_root: Path) -> int:
    return len(_parse_code_asset_recipes(repo_root))


def _parse_code_rocks(repo_root: Path) -> list[tuple[int, str, int, int, int]]:
    path = find_repo_file(
        repo_root,
        ("islwe_generation/src/geology.cpp", "libs/L4_generation/src/geology.cpp"),
    )
    src = path.read_text(encoding="utf-8")
    start = src.find("kRockCatalog = {{")
    if start < 0:
        raise RuntimeError(f"Could not locate kRockCatalog in {path}")
    end = src.find("}};", start)
    block = src[start:end]
    rows: list[tuple[int, str, int, int, int]] = []
    for m in re.finditer(
        r'\{\s*(\d+)\s*,\s*"(rock\.[a-z_]+)"\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)',
        block,
    ):
        # (id, logical_id, density, sigma_ci, gsi) — group 4 is mohs_q16
        rows.append((int(m.group(1)), m.group(2), int(m.group(3)), int(m.group(5)), int(m.group(6))))
    return rows


def _parse_code_living_world_catalogs(
    repo_root: Path,
) -> tuple[
    list[tuple[str, int, int]],
    list[tuple[int, str, int, int]],
    list[str],
]:
    path = find_repo_file(
        repo_root,
        ("islwe_simulation/src/living_world.cpp", "libs/L5_simulation/src/living_world.cpp"),
    )
    src = path.read_text(encoding="utf-8")

    # kSpecies
    s_start = src.find("kSpecies = {{")
    s_end = src.find("}};", s_start)
    sp_block = src[s_start:s_end]
    code_species: list[tuple[str, int, int]] = []
    for m in re.finditer(r'\{\s*\d+\s*,\s*"(species\.[a-z_]+)"\s*,\s*(\d+)\s*,\s*([0-9\']+)', sp_block):
        code_species.append((m.group(1), int(m.group(2)), int(m.group(3).replace("'", ""))))

    # kGoods
    g_start = src.find("kGoods = {{")
    g_end = src.find("}};", g_start)
    g_block = src[g_start:g_end]
    code_goods: list[tuple[int, str, int, int]] = []
    for m in re.finditer(r'\{\s*(\d+)\s*,\s*"(good\.[a-z_]+)"\s*,\s*(\d+)\s*,\s*(\d+)\s*\}', g_block):
        code_goods.append((int(m.group(1)), m.group(2), int(m.group(3)), int(m.group(4))))

    # kRecipes (id, name, inputs, n_in, outputs, n_out, h2o_g, co2_g, dur)
    r_start = src.find("kRecipes = {{")
    r_end = src.find("}};", r_start)
    r_block = src[r_start:r_end]
    goods_mass = {gid: mass for gid, _, _, mass in code_goods}
    code_recipes: list[str] = []
    rec_pat = re.compile(
        r'\{\s*\d+\s*,\s*"(recipe\.[a-z_]+)"\s*,\s*'
        r"\{\{\s*((?:\{\s*\d+\s*,\s*\d+\s*\}\s*,?\s*)+)\s*\}\}\s*,\s*(\d+)\s*,\s*"
        r"\{\{\s*((?:\{\s*\d+\s*,\s*\d+\s*\}\s*,?\s*)+)\s*\}\}\s*,\s*(\d+)\s*,\s*"
        r"(\d+)\s*,\s*(\d+)\s*,\s*[0-9']+?\s*\}"
    )
    for m in rec_pat.finditer(r_block):
        rname = m.group(1)
        code_recipes.append(rname)
        in_pairs = [(int(a), int(b)) for a, b in re.findall(r"\{\s*(\d+)\s*,\s*(\d+)\s*\}", m.group(2))]
        n_in = int(m.group(3))
        out_pairs = [(int(a), int(b)) for a, b in re.findall(r"\{\s*(\d+)\s*,\s*(\d+)\s*\}", m.group(4))]
        n_out = int(m.group(5))
        h2o_g = int(m.group(6))
        co2_g = int(m.group(7))
        in_g = sum(goods_mass[gid] * cnt for gid, cnt in in_pairs[:n_in])
        out_g = sum(goods_mass[gid] * cnt for gid, cnt in out_pairs[:n_out]) + h2o_g + co2_g
        if in_g != out_g or in_g <= 0:
            raise RuntimeError(f"Recipe {rname} fails gram conservation in code: in={in_g}g != out={out_g}g")

    return code_species, code_goods, code_recipes


def verify_catalog_tables(repo_root: Path) -> tuple[str, list[str]]:
    """Cross-check all 5 ISLWE-MONO-SPEC-3.0 catalog tables (12 rocks, 12 species, 18 goods, 12 recipes, 28 assets) against code."""
    spec_path = active_spec_path(repo_root)
    spec = spec_path.read_text(encoding="utf-8")
    errors: list[str] = []

    # 1. 12 Rock Units (§5.2)
    try:
        s52 = spec[spec.index("## 5.2 ") : spec.index("## 5.3 ")]
        spec_rocks = [
            (int(a), b, int(c), int(d), int(e))
            for a, b, c, d, e in re.findall(
                r"\|\s*`(\d+)`\s*\|\s*`(rock\.[a-z_]+)`\s*\|\s*`(\d+)`\s*\|[^|]+\|\s*`(\d+)`\s*\|\s*`(\d+)`\s*\|",
                s52,
            )
        ]
        code_rocks = _parse_code_rocks(repo_root)
        if len(spec_rocks) != 12 or len(code_rocks) != 12 or spec_rocks != code_rocks:
            errors.append(
                f"{spec_path.name} §5.2 rock catalog ({len(spec_rocks)}) != geology.cpp kRockCatalog ({len(code_rocks)})"
            )
    except (ValueError, RuntimeError) as exc:
        errors.append(f"Rock catalog verification error: {exc}")

    # 2-4. 12 Species (§11.2), 18 Goods (§11.3), 12 Production Recipes (§11.3)
    try:
        code_species, code_goods, code_recipes = _parse_code_living_world_catalogs(repo_root)

        s112 = spec[spec.index("## 11.2 ") : spec.index("## 11.3 ")]
        spec_species = [
            (sp, int(tr), int(mg.replace(",", "")))
            for sp, tr, mg in re.findall(
                r"\|\s*\d+\s*\|\s*`(species\.[a-z_]+)`\s*\|\s*`(\d+)`\s*\|\s*`([0-9,]+)`\s*\|",
                s112,
            )
        ]
        if len(spec_species) != 12 or len(code_species) != 12 or spec_species != code_species:
            errors.append(
                f"{spec_path.name} §11.2 species catalog ({len(spec_species)}) != "
                f"living_world.cpp kSpecies ({len(code_species)})"
            )

        s_goods = spec[spec.index("### Embedded Catalog of All 18") : spec.index("### Embedded Catalog of All 12")]
        spec_goods = [
            (int(i), g, int(cr), int(mass))
            for i, g, cr, mass in re.findall(
                r"\|\s*`(\d+)`\s*\|\s*`(good\.[a-z_]+)`\s*\|\s*`(\d+)`\s*\|\s*`(\d+)`\s*\|",
                s_goods,
            )
        ]
        if len(spec_goods) != 18 or len(code_goods) != 18 or spec_goods != code_goods:
            errors.append(
                f"{spec_path.name} §11.3 goods catalog ({len(spec_goods)}) != living_world.cpp kGoods ({len(code_goods)})"
            )

        s_rec = spec[spec.index("### Embedded Catalog of All 12") : spec.index("## 11.4 ")]
        spec_recipes = re.findall(r"\|\s*\d+\s*\|\s*`(recipe\.[a-z_]+)`", s_rec)
        if len(spec_recipes) != 12 or len(code_recipes) != 12 or spec_recipes != code_recipes:
            errors.append(
                f"{spec_path.name} §11.3 recipe catalog ({len(spec_recipes)}) != "
                f"living_world.cpp kRecipes ({len(code_recipes)})"
            )
    except (ValueError, RuntimeError) as exc:
        errors.append(f"Living-world catalog verification error: {exc}")

    # 5. 28 Asset Recipes (§13.1 vs geometry_assets.cpp 27+1 baseline or 28 Phase 8)
    asset_label = "27/28"
    try:
        s131 = spec[spec.index("## 13.1 ") : spec.index("## 13.2 ")]
        spec_assets = re.findall(r"(?:\d+\.\s*`|plus\s*`)([a-z]+\.[a-z_]+)`", s131)
        code_assets = _parse_code_asset_recipes(repo_root)
        asset_label = f"{len(code_assets)}/{len(spec_assets)}"
        if len(spec_assets) != 28:
            errors.append(f"{spec_path.name} §13.1 expected 28 asset recipes, found {len(spec_assets)}")
        elif len(code_assets) == 28:
            code_ids = [sid for _, sid in code_assets]
            if code_ids != spec_assets:
                errors.append(f"{spec_path.name} §13.1 28 asset recipes do not match geometry_assets.cpp kRecipes")
        elif len(code_assets) == 27:
            legacy_aliases = {
                ("Manufactured", ""): "item.ceramic_mug",
                ("Plant", ""): "flora.glow_mushroom",
                ("Cloth", ""): "cloth.expedition_banner",
                ("Damaged", "material.limestone"): "damaged.ashlar_limestone",
                ("Damaged", "material.metal"): "damaged.forged_iron_plate",
            }
            norm_code = [legacy_aliases.get((fam, sid), sid) for fam, sid in code_assets]
            if norm_code != spec_assets[:27] or spec_assets[27] != "species.echo_stalker":
                errors.append(
                    f"{spec_path.name} §13.1 pre-Phase-8 27+1 asset recipe list does not match geometry_assets.cpp"
                )
        else:
            errors.append(f"geometry_assets.cpp kRecipes has unexpected count {len(code_assets)} (expected 27 or 28)")
    except (ValueError, RuntimeError) as exc:
        errors.append(f"Asset recipe catalog verification error: {exc}")

    summary = f"12 rocks, 12 species, 18 goods, 12 recipes, {asset_label} assets"
    return summary, errors


def parse_test_log(log_path: Path) -> tuple[dict[int, int], dict[int, int], int, int]:
    text = log_path.read_text(encoding="utf-8")
    gates: dict[int, int] = {}
    sites: dict[int, int] = {}
    for m in GATE_LINE_RE.finditer(text):
        gate_num = int(m.group(1))
        passed = int(m.group(2))
        total = int(m.group(3))
        gate_sites = int(m.group(4)) if m.group(4) is not None else 0
        failures = int(m.group(5))
        if failures != 0 or passed != total or total == 0:
            raise RuntimeError(
                f"Gate {gate_num} invalid or failed in {log_path}: {passed}/{total} ({failures} failures)"
            )
        gates[gate_num] = total
        sites[gate_num] = gate_sites
    mt = TOTAL_LINE_RE.search(text)
    if not mt:
        raise RuntimeError(f"Could not locate total assertion summary in {log_path}")
    tot_pass, tot_all = int(mt.group(1)), int(mt.group(2))
    tot_sites = int(mt.group(3)) if mt.group(3) is not None else sum(sites.values())
    tot_fail = int(mt.group(4))
    if tot_fail != 0 or tot_pass != tot_all or tot_all == 0:
        raise RuntimeError(f"Test suite had failures in {log_path}: {tot_pass}/{tot_all}")
    if sum(gates.values()) != tot_all:
        raise RuntimeError(f"Sum of gate counts ({sum(gates.values())}) != reported total ({tot_all})")
    return gates, sites, tot_all, tot_sites


def verify_conformance_rollup(repo_root: Path) -> list[str]:
    path = repo_root / "docs" / "CONFORMANCE.md"
    if not path.is_file():
        return ["docs/CONFORMANCE.md is missing"]
    text = path.read_text(encoding="utf-8")
    spec_path = active_spec_path(repo_root)
    spec_text = spec_path.read_text(encoding="utf-8") if spec_path.is_file() else ""

    rows: list[tuple[str, list[int]]] = []
    pat = re.compile(
        r"^\| (Category [1-4]: [^|]+|\*\*Total\*\*) \| [^|]+ \| "
        r"\**(\d+)\** \| \**(\d+)\** \| \**(\d+)\** \| \**(\d+)\** \| \**(\d+)\** \| \**(\d+)\** \|$"
    )
    allowed_statuses = {"verified", "implemented", "open", "hardware-gated", "deferred"}
    status_order = ["verified", "implemented", "open", "hardware-gated", "deferred"]
    sec_counts: dict[str, dict[str, int]] = {}
    sec_ids: dict[str, set[str]] = {}
    cur_sec: str | None = None
    errors: list[str] = []

    for idx, line in enumerate(text.splitlines(), start=1):
        if sm := re.match(r"^## (Category [1-4]: .+)$", line):
            cur_sec = sm.group(1).strip()
            sec_counts.setdefault(cur_sec, {k: 0 for k in status_order})
            sec_ids.setdefault(cur_sec, set())
            continue
        m = pat.match(line)
        if m:
            rows.append((m.group(1).strip(), [int(m.group(i)) for i in range(2, 8)]))
            continue
        if cur_sec is not None:
            rm = re.match(r"^\|\s*`([^`]+)`\s*\|[^|]+\|[^|]+\|[^|]+\|\s*`([^`]+)`\s*\|$", line)
            if rm:
                item_id, st = rm.group(1).strip(), rm.group(2).strip()
                if st not in allowed_statuses:
                    errors.append(
                        f"docs/CONFORMANCE.md:{idx}: invalid conformance status `{st}` "
                        f"(allowed: {sorted(allowed_statuses)})"
                    )
                else:
                    sec_counts[cur_sec][st] += 1
                    sec_ids[cur_sec].add(item_id)

    if len(rows) != 5:
        errors.append(f"docs/CONFORMANCE.md expected 5 rollup rows (4 categories + Total), found {len(rows)}")
        return errors

    for name, nums in rows:
        if nums[0] != sum(nums[1:]):
            errors.append(f"docs/CONFORMANCE.md row '{name}' total {nums[0]} != sum({nums[1:]})")
        if name != "**Total**":
            if name not in sec_counts:
                errors.append(f"docs/CONFORMANCE.md rollup category '{name}' missing matching ## section")
            else:
                actual_vec = [sum(sec_counts[name].values())] + [sec_counts[name][k] for k in status_order]
                if nums != actual_vec:
                    errors.append(f"docs/CONFORMANCE.md rollup '{name}' {nums} != row-summed {actual_vec}")

    tot = [sum(r[1][i] for r in rows[:-1]) for i in range(6)]
    if tot != rows[-1][1]:
        errors.append(f"docs/CONFORMANCE.md Total row {rows[-1][1]} != column sum {tot}")

    # Cross-check completeness against active SPECIFICATION.md (59 H2 sections, S01-S18, 36 ALG-*-v3)
    if spec_text:
        expected_h2 = {f"§{m}" for m in re.findall(r"^## (\d+\.\d+)\s+", spec_text, flags=re.M)}
        cat1_ids = next((ids for k, ids in sec_ids.items() if k.startswith("Category 1:")), set())
        if expected_h2 and cat1_ids != expected_h2:
            errors.append(
                f"docs/CONFORMANCE.md Category 1 sections mismatch vs {spec_path.name}: "
                f"missing={sorted(expected_h2 - cat1_ids)[:5]} extra={sorted(cat1_ids - expected_h2)[:5]}"
            )
        expected_scenes = {f"S{i:02d}" for i in range(1, 19)}
        cat3_ids = next((ids for k, ids in sec_ids.items() if k.startswith("Category 3:")), set())
        if cat3_ids != expected_scenes:
            errors.append(
                f"docs/CONFORMANCE.md Category 3 scenes mismatch: missing={sorted(expected_scenes - cat3_ids)}"
            )
        if "## 16.6 " in spec_text and "# Appendix A" in spec_text:
            p166 = spec_text[spec_text.index("## 16.6 ") : spec_text.index("# Appendix A")]
            expected_algs = set(re.findall(r"^\|\s*`(ALG-[A-Z0-9-]+-v3)`\s*\|", p166, flags=re.M))
            cat4_ids = next((ids for k, ids in sec_ids.items() if k.startswith("Category 4:")), set())
            if cat4_ids != expected_algs:
                errors.append(
                    f"docs/CONFORMANCE.md Category 4 ALG-*-v3 mismatch: "
                    f"missing={sorted(expected_algs - cat4_ids)[:5]} extra={sorted(cat4_ids - expected_algs)[:5]}"
                )

    return errors


def verify_conformance_part_files(repo_root: Path) -> list[str]:
    errors: list[str] = []
    conformance_path = repo_root / "docs" / "CONFORMANCE.md"
    if not conformance_path.is_file():
        return ["docs/CONFORMANCE.md is missing"]

    conformance_text = conformance_path.read_text(encoding="utf-8")
    ledger_statuses: dict[str, str] = {}
    placeholder_re = re.compile(r"(Pending M3|Awaiting Phase 10[–-]12)", re.IGNORECASE)
    for idx, line in enumerate(conformance_text.splitlines(), start=1):
        if m := re.match(r"^\|\s*`([^`]+)`\s*\|[^|]+\|[^|]+\|([^|]+)\|\s*`([^`]+)`\s*\|$", line):
            lid, notes, st = m.group(1).strip(), m.group(2), m.group(3).strip()
            ledger_statuses[lid] = st
            if placeholder_re.search(notes):
                errors.append(f"docs/CONFORMANCE.md:{idx}: placeholder reason in '{lid}'")

    part_dir = repo_root / "docs" / "conformance"
    allowed_req_statuses = {"verified", "open", "hardware-gated", "deferred"}
    req_statuses_by_ledger: dict[str, list[str]] = {}
    for p_idx in range(1, 17):
        part_path = part_dir / f"part-{p_idx:02d}.md"
        if not part_path.is_file():
            errors.append(f"Missing requirement file docs/conformance/part-{p_idx:02d}.md")
            continue
        for l_idx, line in enumerate(part_path.read_text(encoding="utf-8").splitlines(), start=1):
            rm = re.match(r"^\|\s*`([^`]+)`\s*\|\s*`([^`]+)`\s*\|[^|]+\|[^|]+\|([^|]+)\|\s*`([^`]+)`\s*\|$", line)
            if not rm:
                continue
            req_id, lid, notes, st = rm.group(1).strip(), rm.group(2).strip(), rm.group(3), rm.group(4).strip()
            if st not in allowed_req_statuses:
                errors.append(
                    f"docs/conformance/part-{p_idx:02d}.md:{l_idx}: invalid status `{st}` on `{req_id}`"
                )
            if placeholder_re.search(notes):
                errors.append(
                    f"docs/conformance/part-{p_idx:02d}.md:{l_idx}: placeholder reason on `{req_id}`"
                )
            req_statuses_by_ledger.setdefault(lid, []).append(st)

    for lid, st in ledger_statuses.items():
        child_statuses = req_statuses_by_ledger.get(lid, [])
        if not child_statuses:
            errors.append(f"docs/CONFORMANCE.md ledger ID '{lid}' has no requirement rows in docs/conformance/part-*.md")
            continue
        if st == "verified" and any(cs != "verified" for cs in child_statuses):
            errors.append(
                f"docs/CONFORMANCE.md ledger ID '{lid}' is `verified` but has non-verified child rows: {child_statuses}"
            )

    spec_path = active_spec_path(repo_root)
    if spec_path.is_file():
        spec_text = spec_path.read_text(encoding="utf-8")
        if "**Open items: `0`" not in spec_text:
            errors.append(f"{spec_path.name} Appendix B must report `Open items: \\`0\\``")

    return errors


def fmt_int(n: int) -> str:
    return f"{n:,}"


def verify_readme_counts(readme: str, gates: dict[int, int], total: int, lex_count: int, recipe_count: int) -> list[str]:
    errors: list[str] = []
    gate_targets = {
        1: "gate_1_crypto_math_config",
        2: "gate_2_spatial_and_predicates",
        3: "gate_3_sdf_surfacenets_portal_lattice",
        4: "gate_4_geology_hydro_gas_structure_dungeons",
        5: "gate_5_ecology_economy_epistemic_realization",
        6: "gate_6_persistence_crash_recovery_sandbox",
        7: "gate_7_media_audio_klatt_bidi",
        8: "gate_8_vulkan_shadowed_ggx_screenshots",
    }
    for g, target in gate_targets.items():
        if g not in gates:
            continue
        expected = fmt_int(gates[g])
        pat = re.compile(rf"\|\s*`{target}`\s*\|[^|]+\|(?:[^|]+\|)?\s*`({re.escape(expected)})`\s*\|")
        if not pat.search(readme):
            errors.append(f"README.md gate table mismatch for {target}: expected `{expected}`")

    if len(gates) == 8:
        tot_str = fmt_int(total)
        headless_str = fmt_int(total - gates[8])
        g8_str = fmt_int(gates[8])
        if f"`{tot_str}`" not in readme:
            errors.append(f"README.md missing total assertion count `{tot_str}`")
        if f"`{headless_str}`" not in readme:
            errors.append(f"README.md missing headless Gates 1-7 assertion count `{headless_str}`")
        if f"`{g8_str}`" not in readme:
            errors.append(f"README.md missing Gate 8 assertion count `{g8_str}`")

    if str(lex_count) not in readme:
        errors.append(f"README.md missing exact Klatt lexicon entry count {lex_count}")
    if (
        f"{recipe_count} 3D subject" not in readme
        and f"{recipe_count} procedural 3D" not in readme
        and f"{recipe_count} canonical" not in readme
    ):
        errors.append(f"README.md missing exact asset recipe count ({recipe_count})")
    return errors


def verify_status_counts(status: str, gates: dict[int, int], total: int, lex_count: int, recipe_count: int) -> list[str]:
    errors: list[str] = []
    if len(gates) == 8:
        tot_str = fmt_int(total)
        if f"`{tot_str}`" not in status:
            errors.append(f"docs/STATUS.md missing total assertion count `{tot_str}`")
    for g, cnt in gates.items():
        s = fmt_int(cnt)
        if f"Gate {g} (`{s}`" not in status:
            errors.append(f"docs/STATUS.md missing `Gate {g} (`{s}`...)` citation")
    if str(lex_count) not in status:
        errors.append(f"docs/STATUS.md missing exact Klatt lexicon entry count {lex_count}")
    if str(recipe_count) not in status:
        errors.append(f"docs/STATUS.md missing exact asset recipe count {recipe_count}")
    return errors


def verify_banned_phrases(repo_root: Path) -> list[str]:
    errors: list[str] = []
    docs = [
        repo_root / "README.md",
        repo_root / "SPECIFICATION.md",
        repo_root / "CONTRIBUTING.md",
        repo_root / "SECURITY.md",
        repo_root / "docs" / "STATUS.md",
        repo_root / "docs" / "ARCHITECTURE.md",
        repo_root / "docs" / "CONTROLS.md",
        repo_root / "docs" / "REPLAY_FORMAT.md",
        repo_root / "CHANGELOG.md",
    ]
    for path in docs:
        if not path.exists():
            continue
        lines = path.read_text(encoding="utf-8").splitlines()
        for idx, line in enumerate(lines, start=1):
            low = line.lower()
            for phrase, reason in BANNED_PHRASES:
                if phrase in low:
                    if re.search(rf"\b(no|not|without|rather than|replaced|removed)\b[^.\n]{{0,32}}{re.escape(phrase)}", low):
                        continue
                    errors.append(f"{path.relative_to(repo_root)}:{idx}: banned phrase '{phrase}' ({reason})")
    return errors


def verify_architecture_vendored_list(repo_root: Path) -> list[str]:
    """Verify docs/ARCHITECTURE.md's Ring-1 vendored library list matches third_party.lock.toml exactly."""
    lock_path = repo_root / "third_party" / "third_party.lock.toml"
    arch_path = repo_root / "docs" / "ARCHITECTURE.md"
    if not lock_path.is_file():
        return ["third_party/third_party.lock.toml is missing"]
    if not arch_path.is_file():
        return ["docs/ARCHITECTURE.md is missing"]

    data = tomllib.loads(lock_path.read_text(encoding="utf-8"))
    deps = data.get("dependency", [])
    expected = {
        (str(d.get("name", "")).lower(), str(d.get("upstream_version", "")).lstrip("v").lower())
        for d in deps
    }
    text = arch_path.read_text(encoding="utf-8")
    m = re.search(r"surgical Ring-1 libraries\s*\(([^)]+)\)", text)
    if not m:
        return ["docs/ARCHITECTURE.md missing 'surgical Ring-1 libraries (...)' clause"]

    errors: list[str] = []
    found: set[tuple[str, str]] = set()
    tag_re = re.compile(r"^v\d+\.\d+\.\d+$")
    dep_re = re.compile(r"^([A-Za-z0-9_.-]+)\s+v?(\d+(?:\.\d+)+)$")
    for span in re.findall(r"`([^`]+)`", m.group(1)):
        s = span.strip()
        if tag_re.match(s):
            continue
        dm = dep_re.match(s)
        if not dm:
            errors.append(f"docs/ARCHITECTURE.md: unrecognized entry {s!r} in surgical Ring-1 libraries list")
            continue
        entry = (dm.group(1).lower(), dm.group(2).lower())
        if entry in found:
            errors.append(f"docs/ARCHITECTURE.md: duplicate entry {entry[0]} {entry[1]} in surgical Ring-1 libraries list")
        found.add(entry)

    missing = sorted(expected - found)
    extra = sorted(found - expected)
    for name, ver in missing:
        errors.append(f"docs/ARCHITECTURE.md missing vendored Ring-1 dependency '{name} {ver}' from third_party.lock.toml")
    for name, ver in extra:
        errors.append(f"docs/ARCHITECTURE.md lists unexpected/mismatched vendored Ring-1 dependency '{name} {ver}'")
    return errors


def verify_lockfile_disclosures(repo_root: Path) -> list[str]:
    """Verify every active Ring-1 [[dependency]] in third_party.lock.toml is disclosed in README/CONTRIBUTING/CHANGELOG and ARCHITECTURE (§1.4)."""
    lock_path = repo_root / "third_party" / "third_party.lock.toml"
    if not lock_path.is_file():
        return ["third_party/third_party.lock.toml is missing"]
    data = tomllib.loads(lock_path.read_text(encoding="utf-8"))
    deps = data.get("dependency", [])
    errors: list[str] = []
    for doc_name in ("README.md", "CONTRIBUTING.md", "CHANGELOG.md"):
        doc_path = repo_root / doc_name
        if not doc_path.is_file():
            errors.append(f"{doc_name} is missing (required for §1.4 Ring-1 disclosure)")
            continue
        text_low = doc_path.read_text(encoding="utf-8").lower()
        for dep in deps:
            name = str(dep.get("name", ""))
            ver = str(dep.get("upstream_version", ""))
            if name.lower() not in text_low or (ver and ver.lower() not in text_low):
                errors.append(f"{doc_name} must disclose vendored Ring-1 dependency '{name}' version '{ver}' (§1.4)")
    errors.extend(verify_architecture_vendored_list(repo_root))
    return errors


def verify_no_laptop_figures(repo_root: Path) -> list[str]:
    """Enforce absence of local laptop figures/references in ci_benchmarks.json, README.md, and docs/STATUS.md."""
    errors: list[str] = []
    bench_path = repo_root / "docs" / "benchmarks" / "ci_benchmarks.json"
    if bench_path.is_file():
        import json

        data = json.loads(bench_path.read_text(encoding="utf-8"))
        if "local_hardware" in data:
            errors.append("docs/benchmarks/ci_benchmarks.json must not contain 'local_hardware' laptop entries")
    pat = re.compile(r"\b(?:Iris Xe|V-25)\b", re.IGNORECASE)
    for rel in ("README.md", "docs/STATUS.md"):
        p = repo_root / rel
        if not p.is_file():
            continue
        for idx, line in enumerate(p.read_text(encoding="utf-8").splitlines(), start=1):
            m = pat.search(line)
            if m:
                errors.append(f"{rel}:{idx}: disallowed laptop result reference {m.group(0)!r}")
    return errors


def verify_version_sync(repo_root: Path) -> list[str]:
    errors: list[str] = []
    cmake = (repo_root / "CMakeLists.txt").read_text(encoding="utf-8")
    m = re.search(r"project\(ISLWE\s+VERSION\s+(\d+\.\d+\.\d+)", cmake)
    if not m:
        return ["Could not parse project(ISLWE VERSION ...) from CMakeLists.txt"]
    ver = m.group(1)
    major_minor = ".".join(ver.split(".")[:2])
    readme = (repo_root / "README.md").read_text(encoding="utf-8")
    if f"`{ver}`" not in readme:
        errors.append(f"README.md does not mention CMake version `{ver}`")
    changelog = (repo_root / "CHANGELOG.md").read_text(encoding="utf-8")
    if f"## [{ver}]" not in changelog:
        errors.append(f"CHANGELOG.md missing heading `## [{ver}]`")
    types_hpp = find_repo_file(
        repo_root,
        ("islwe_core/include/islwe/core/types.hpp", "libs/L0_core/include/islwe/core/types.hpp"),
    ).read_text(encoding="utf-8")
    if re.search(r'#\s*define\s+ISLWE_VERSION_STRING\s+"', types_hpp):
        errors.append("types.hpp must not define a fallback ISLWE_VERSION_STRING literal")
    security_md = (repo_root / "SECURITY.md").read_text(encoding="utf-8")
    if f"`{major_minor}.x`" not in security_md:
        errors.append(f"SECURITY.md does not list supported release line `{major_minor}.x`")
    return errors


def run_self_test() -> int:
    import json
    import tempfile

    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        (root / "docs" / "benchmarks").mkdir(parents=True)
        (root / "docs" / "benchmarks" / "ci_benchmarks.json").write_text(json.dumps({"ci": {}}), encoding="utf-8")
        (root / "README.md").write_text("# Clean README\n", encoding="utf-8")
        (root / "docs" / "STATUS.md").write_text("# Clean Status\n", encoding="utf-8")
        assert verify_no_laptop_figures(root) == []

        # Planted local_hardware key must fail
        (root / "docs" / "benchmarks" / "ci_benchmarks.json").write_text(
            json.dumps({"ci": {}, "local_hardware": {"gpu": "fake"}}), encoding="utf-8"
        )
        assert verify_no_laptop_figures(root), "Expected failure for local_hardware key"

        # Planted Iris Xe / V-25 reference in STATUS.md must fail
        (root / "docs" / "benchmarks" / "ci_benchmarks.json").write_text(json.dumps({"ci": {}}), encoding="utf-8")
        (root / "docs" / "STATUS.md").write_text("Compared with local Intel Iris Xe (V-25).\n", encoding="utf-8")
        errs = verify_no_laptop_figures(root)
        assert any("Iris Xe" in e for e in errs), errs

        # Architecture vendored-library list checks (exact match + 4 negative cases)
        (root / "third_party").mkdir(parents=True)
        (root / "third_party" / "third_party.lock.toml").write_text(
            '[[dependency]]\nname = "zstd"\nupstream_version = "1.5.7"\n'
            '[[dependency]]\nname = "meshoptimizer"\nupstream_version = "1.3"\n'
            '[[dependency]]\nname = "manifold"\nupstream_version = "4.0.0"\n'
            '[[dependency]]\nname = "joltphysics"\nupstream_version = "5.7.0"\n',
            encoding="utf-8",
        )
        arch_path = root / "docs" / "ARCHITECTURE.md"
        arch_path.write_text(
            "while surgical Ring-1 libraries (`zstd 1.5.7` in `v3.0.0`, `meshoptimizer 1.3` in `v3.1.0`, "
            "`manifold 4.0.0` and `joltphysics 5.7.0` in `v3.3.0`) are vendored.\n",
            encoding="utf-8",
        )
        assert verify_architecture_vendored_list(root) == []

        # Missing dependency must fail
        arch_path.write_text(
            "while surgical Ring-1 libraries (`zstd 1.5.7` in `v3.0.0`, `meshoptimizer 1.3` in `v3.1.0`, "
            "`manifold 4.0.0` in `v3.3.0`) are vendored.\n",
            encoding="utf-8",
        )
        errs = verify_architecture_vendored_list(root)
        assert any("joltphysics 5.7.0" in e for e in errs), errs

        # Extra dependency must fail
        arch_path.write_text(
            "while surgical Ring-1 libraries (`zstd 1.5.7` in `v3.0.0`, `meshoptimizer 1.3` in `v3.1.0`, "
            "`manifold 4.0.0`, `joltphysics 5.7.0`, and `fakelib 9.9.9` in `v3.3.0`) are vendored.\n",
            encoding="utf-8",
        )
        errs = verify_architecture_vendored_list(root)
        assert any("fakelib 9.9.9" in e for e in errs), errs

        # Wrong version must fail
        arch_path.write_text(
            "while surgical Ring-1 libraries (`zstd 1.5.7` in `v3.0.0`, `meshoptimizer 1.3` in `v3.1.0`, "
            "`manifold 3.9.0` and `joltphysics 5.7.0` in `v3.3.0`) are vendored.\n",
            encoding="utf-8",
        )
        errs = verify_architecture_vendored_list(root)
        assert any("manifold 4.0.0" in e for e in errs) and any("manifold 3.9.0" in e for e in errs), errs

        # Missing clause must fail
        arch_path.write_text("# Architecture without Ring-1 list\n", encoding="utf-8")
        errs = verify_architecture_vendored_list(root)
        assert any("missing 'surgical Ring-1 libraries" in e for e in errs), errs

    print(
        "OK: verify_doc_counts.py --self-test passed "
        "(no-laptop-figures positive + 2 negative checks; architecture-vendored-list positive + 4 negative checks)."
    )
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parent.parent)
    ap.add_argument("--test-log", type=Path, default=None, help="Path to captured islwe_tests stdout")
    ap.add_argument("--skip-version-check", action="store_true", help="Skip version sync check during intermediate commits")
    ap.add_argument("--self-test", action="store_true", help="Run built-in negative self-tests and exit")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    repo_root = args.repo_root.resolve()
    lex_count = count_klatt_lexicon_entries(repo_root)
    recipe_count = count_part13_recipes(repo_root)

    errors: list[str] = []
    cite_count, cite_errors = verify_spec_citations(repo_root)
    errors.extend(cite_errors)
    catalog_summary, catalog_errors = verify_catalog_tables(repo_root)
    errors.extend(catalog_errors)
    errors.extend(verify_banned_phrases(repo_root))
    errors.extend(verify_conformance_rollup(repo_root))
    errors.extend(verify_conformance_part_files(repo_root))
    errors.extend(verify_lockfile_disclosures(repo_root))
    errors.extend(verify_no_laptop_figures(repo_root))
    if not args.skip_version_check:
        errors.extend(verify_version_sync(repo_root))

    for helper in ("check_hygiene_and_determinism.py", "sync_spec.py"):
        helper_path = repo_root / "scripts" / helper
        if helper_path.is_file():
            cmd = [sys.executable, str(helper_path), "--repo-root", str(repo_root)]
            if helper == "sync_spec.py":
                cmd.append("--check")
            res = subprocess.run(cmd, capture_output=True, text=True, check=False)
            if res.returncode != 0:
                errors.append(res.stderr.strip() or f"{helper} failed with exit code {res.returncode}")

    bench_data = repo_root / "docs" / "benchmarks" / "ci_benchmarks.json"
    version = re.search(r"project\(ISLWE\s+VERSION\s+(\d+\.\d+\.\d+)", (repo_root / "CMakeLists.txt").read_text(encoding="utf-8"))
    # Only a complete clone has the tags and the commit that was measured. In CI that is the job "Format & Static Analysis".
    shallow = subprocess.run(
        ["git", "-C", str(repo_root), "rev-parse", "--is-shallow-repository"], capture_output=True, text=True, check=False
    ).stdout.strip()
    if bench_data.exists():
        res = subprocess.run(
            [
                sys.executable,
                str(repo_root / "scripts" / "generate_bench_table.py"),
                "--check",
                "--data",
                str(bench_data),
                "--readme",
                str(repo_root / "README.md"),
                *(["--release", version.group(1)] if version and shallow == "false" else []),
            ],
            capture_output=True,
            text=True,
            check=False,
        )
        if res.returncode != 0:
            errors.append(res.stderr.strip() or "README.md benchmark table drifted from docs/benchmarks/ci_benchmarks.json")
    else:
        errors.append("docs/benchmarks/ci_benchmarks.json is missing")

    gates: dict[int, int] = {}
    sites: dict[int, int] = {}
    total = 0
    total_sites = 0
    if args.test_log is not None:
        gates, sites, total, total_sites = parse_test_log(args.test_log)
        readme = (repo_root / "README.md").read_text(encoding="utf-8")
        status = (repo_root / "docs" / "STATUS.md").read_text(encoding="utf-8")
        errors.extend(verify_readme_counts(readme, gates, total, lex_count, recipe_count))
        errors.extend(verify_status_counts(status, gates, total, lex_count, recipe_count))

    if errors:
        print("Documentation drift / truthfulness check FAILED:", file=sys.stderr)
        for e in errors[:60]:
            print(f"  - {e}", file=sys.stderr)
        if len(errors) > 60:
            print(f"  ... and {len(errors) - 60} more errors", file=sys.stderr)
        return 1

    gate_summary = (
        f"{len(gates)} gates ({fmt_int(total)} assertions / {fmt_int(total_sites)} check sites), " if gates else ""
    )
    print(
        f"OK: verified {gate_summary}{cite_count} § citations, catalogs ({catalog_summary}), "
        f"Klatt lexicon ({lex_count} entries), CONFORMANCE rollup, spec sync, hygiene lint, version sync, "
        f"and banned-phrase audit."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
