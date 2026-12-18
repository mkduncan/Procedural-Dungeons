#!/usr/bin/env python3
"""Offline BLAKE3-256 lockfile verifier for third_party/vendor/ dependencies (§1.4, §2.2)."""

from __future__ import annotations

import argparse
import hashlib
import pathlib
import struct
import sys
import tempfile
import tomllib

# RFC / reference BLAKE3 constants
_IV = (
    0x6A09E667,
    0xBB67AE85,
    0x3C6EF372,
    0xA54FF53A,
    0x510E527F,
    0x9B05688C,
    0x1F83D9AB,
    0x5BE0CD19,
)
_MSG_PERM = (2, 6, 3, 10, 7, 0, 4, 13, 1, 11, 12, 5, 9, 14, 15, 8)
_CHUNK_START = 1 << 0
_CHUNK_END = 1 << 1
_PARENT = 1 << 2
_ROOT = 1 << 3
_MASK32 = 0xFFFFFFFF


def _rotr32(x: int, n: int) -> int:
    return ((x >> n) | (x << (32 - n))) & _MASK32


def _g(state: list[int], a: int, b: int, c: int, d: int, mx: int, my: int) -> None:
    state[a] = (state[a] + state[b] + mx) & _MASK32
    state[d] = _rotr32(state[d] ^ state[a], 16)
    state[c] = (state[c] + state[d]) & _MASK32
    state[b] = _rotr32(state[b] ^ state[c], 12)
    state[a] = (state[a] + state[b] + my) & _MASK32
    state[d] = _rotr32(state[d] ^ state[a], 8)
    state[c] = (state[c] + state[d]) & _MASK32
    state[b] = _rotr32(state[b] ^ state[c], 7)


def _compress(cv: list[int], block_words: list[int], counter: int, block_len: int, flags: int) -> list[int]:
    s = [
        cv[0],
        cv[1],
        cv[2],
        cv[3],
        cv[4],
        cv[5],
        cv[6],
        cv[7],
        _IV[0],
        _IV[1],
        _IV[2],
        _IV[3],
        counter & _MASK32,
        (counter >> 32) & _MASK32,
        block_len,
        flags,
    ]
    m = list(block_words)
    for round_idx in range(7):
        _g(s, 0, 4, 8, 12, m[0], m[1])
        _g(s, 1, 5, 9, 13, m[2], m[3])
        _g(s, 2, 6, 10, 14, m[4], m[5])
        _g(s, 3, 7, 11, 15, m[6], m[7])
        _g(s, 0, 5, 10, 15, m[8], m[9])
        _g(s, 1, 6, 11, 12, m[10], m[11])
        _g(s, 2, 7, 8, 13, m[12], m[13])
        _g(s, 3, 4, 9, 14, m[14], m[15])
        if round_idx != 6:
            m = [m[p] for p in _MSG_PERM]
    for i in range(8):
        s[i] ^= s[i + 8]
        s[i + 8] ^= cv[i]
    return s


def _words_from_bytes(block: bytes) -> list[int]:
    padded = block.ljust(64, b"\x00")
    return list(struct.unpack("<16I", padded))


def _chunk_cv(chunk_bytes: bytes, chunk_counter: int, is_root_only: bool) -> list[int]:
    cv = list(_IV[:8])
    n = len(chunk_bytes)
    blocks = max(1, (n + 63) // 64)
    for bi in range(blocks):
        start = bi * 64
        end = min(n, start + 64)
        blk = chunk_bytes[start:end]
        flags = 0
        if bi == 0:
            flags |= _CHUNK_START
        if bi == blocks - 1:
            flags |= _CHUNK_END
            if is_root_only:
                flags |= _ROOT
        out = _compress(cv, _words_from_bytes(blk), chunk_counter, len(blk), flags)
        cv = out[:8]
    return cv


def _parent_cv(left_cv: list[int], right_cv: list[int], is_root: bool) -> list[int]:
    block_words = left_cv + right_cv
    flags = _PARENT | (_ROOT if is_root else 0)
    return _compress(list(_IV[:8]), block_words, 0, 64, flags)[:8]


def blake3_256(data: bytes) -> bytes:
    if len(data) <= 1024:
        cv = _chunk_cv(data, 0, True)
        return struct.pack("<8I", *cv)

    stack: list[list[int]] = []
    chunk_counter = 0
    total = len(data)
    off = 0
    while off + 1024 < total:
        cv = _chunk_cv(data[off : off + 1024], chunk_counter, False)
        chunk_counter += 1
        total_chunks = chunk_counter
        while (total_chunks & 1) == 0:
            right = cv
            left = stack.pop()
            cv = _parent_cv(left, right, False)
            total_chunks >>= 1
        stack.append(cv)
        off += 1024

    cv = _chunk_cv(data[off:total], chunk_counter, False)
    while len(stack) > 1:
        left = stack.pop()
        cv = _parent_cv(left, cv, False)
    left = stack.pop()
    cv = _parent_cv(left, cv, True)
    return struct.pack("<8I", *cv)


def blake3_hex(data: bytes) -> str:
    return blake3_256(data).hex()


def compute_tree_blake3_hex(root_dir: pathlib.Path) -> str:
    if not root_dir.is_dir():
        raise FileNotFoundError(f"Vendor path is not a directory: {root_dir}")
    entries: list[tuple[bytes, bytes]] = []
    for p in root_dir.rglob("*"):
        if p.is_file():
            rel = p.relative_to(root_dir).as_posix().encode("utf-8")
            raw = p.read_bytes()
            entries.append((rel, raw))
    entries.sort(key=lambda item: item[0])
    chunks: list[bytes] = []
    for rel_utf8, raw in entries:
        chunks.append(rel_utf8)
        chunks.append(b"\x00")
        chunks.append(struct.pack("<Q", len(raw)))
        chunks.append(raw)
    return blake3_hex(b"".join(chunks))


ALLOWED_RING1_LIBS = {
    "sdl3",
    "volk",
    "vulkan-headers",
    "vulkanmemoryallocator",
    "joltphysics",
    "manifold",
    "recastdetour",
    "meshoptimizer",
    "zstd",
    "ktx-software",
    "freetype",
    "harfbuzz",
}
ALLOWED_OPTIONAL_RING1_LIBS = {"libmysofa", "cgltf"}
PROHIBITED_LIBS = {
    "raylib",
    "imgui",
    "dear_imgui",
    "dearimgui",
    "icu4c",
    "icu",
    "entt",
    "predicates.c",
    "shewchuk",
    "lz4",
    "cgal",
    "ffmpeg",
    "cuda",
    "optix",
    "lua",
    "luajit",
    "python",
    "quickjs",
    "v8",
    "duktape",
}


def compute_path_sha256_hex(target: pathlib.Path) -> str:
    h = hashlib.sha256()
    if target.is_file():
        h.update(target.read_bytes())
        return h.hexdigest()
    if not target.is_dir():
        raise FileNotFoundError(f"Data asset path does not exist: {target}")
    files = sorted((p for p in target.rglob("*") if p.is_file()), key=lambda p: p.relative_to(target).as_posix().encode("utf-8"))
    for p in files:
        rel = p.relative_to(target).as_posix().encode("utf-8")
        raw = p.read_bytes()
        h.update(rel)
        h.update(b"\x00")
        h.update(struct.pack("<Q", len(raw)))
        h.update(raw)
    return h.hexdigest()


def self_test() -> None:
    empty_got = blake3_hex(b"")
    empty_exp = "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262"
    if empty_got != empty_exp:
        raise AssertionError(f"BLAKE3 empty vector mismatch: got {empty_got}, expected {empty_exp}")

    seq_256_got = blake3_hex(bytes(range(256)))
    seq_256_exp = "4a495ba42461748eca8fdad618f976aa726cc2903de9fcb40735a786ac1c196b"
    if seq_256_got != seq_256_exp:
        raise AssertionError(f"BLAKE3 256B vector mismatch: got {seq_256_got}, expected {seq_256_exp}")

    seq_1024_got = blake3_hex(bytes(i % 251 for i in range(1024)))
    seq_1024_exp = "42214739f095a406f3fc83deb889744ac00df831c10daa55189b5d121c855af7"
    if seq_1024_got != seq_1024_exp:
        raise AssertionError(f"BLAKE3 1024B vector mismatch: got {seq_1024_got}, expected {seq_1024_exp}")

    seq_1025_got = blake3_hex(bytes(i % 251 for i in range(1025)))
    seq_1025_exp = "d00278ae47eb27b34faecf67b4fe263f82d5412916c1ffd97c8cb7fb814b8444"
    if seq_1025_got != seq_1025_exp:
        raise AssertionError(f"BLAKE3 1025B vector mismatch: got {seq_1025_got}, expected {seq_1025_exp}")

    seq_5121 = bytes(i % 251 for i in range(5121))
    got_5121 = blake3_hex(seq_5121)
    exp_5121 = "628bd2cb2004694adaab7bbd778a25df25c47b9d4155a55f8fbd79f2fe154cff"
    if got_5121 != exp_5121:
        raise AssertionError(f"BLAKE3 5121B vector mismatch: got {got_5121}, expected {exp_5121}")

    # Negative lockfile enforcement checks in isolated tempdir
    with tempfile.TemporaryDirectory() as tmp:
        root = pathlib.Path(tmp)
        (root / "third_party" / "vendor" / "rogue_lib").mkdir(parents=True)
        (root / "third_party" / "vendor" / "rogue_lib" / "a.c").write_bytes(b"int x;\n")
        (root / "third_party" / "THIRD_PARTY_NOTICES.md").write_text("# Notices\n", encoding="utf-8")
        (root / "third_party" / "third_party.lock.toml").write_text("schema_version = 1\n", encoding="utf-8")
        if verify_lockfile(root, False, quiet=True) == 0:
            raise AssertionError("Expected verify_lockfile to reject undeclared vendor dir 'rogue_lib'")

        (root / "third_party" / "vendor" / "raylib").mkdir(parents=True)
        (root / "third_party" / "vendor" / "raylib" / "LICENSE").write_bytes(b"MIT\n")
        (root / "third_party" / "third_party.lock.toml").write_text(
            'schema_version = 1\n'
            '[[build_tool]]\nname = "glslangValidator"\nrole = "offline_spirv_compiler"\n'
            'executable = "glslangValidator"\nversion_string = "16.7.0"\nplatform = "linux-x64"\n'
            'sdk_or_package_version = "x"\ninstaller_script = "scripts/a.sh"\n'
            'binary_or_installer_sha256 = "' + ("0" * 64) + '"\nlinked_at_runtime = true\n',
            encoding="utf-8",
        )
        if verify_lockfile(root, False, quiet=True) == 0:
            raise AssertionError("Expected verify_lockfile to reject linked_at_runtime = true and banned raylib")

    # 1.4-R4a: Verify every §1.4 prohibited family (all 10 excluded families) is rejected both as a vendor dir
    # and as a declared [[dependency]] entry.
    for banned in ("raylib", "imgui", "icu4c", "entt", "predicates.c", "lz4", "cgal", "ffmpeg", "cuda", "lua"):
        assert banned in PROHIBITED_LIBS, f"{banned} missing from PROHIBITED_LIBS"
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            vdir = root / "third_party" / "vendor" / banned
            vdir.mkdir(parents=True)
            lic = vdir / "LICENSE"
            lic.write_bytes(b"MIT License\n")
            (root / "third_party" / "THIRD_PARTY_NOTICES.md").write_text("# Notices\nMIT License\n", encoding="utf-8")
            (root / "third_party" / "third_party.lock.toml").write_text("schema_version = 1\n", encoding="utf-8")
            if verify_lockfile(root, False, quiet=True) == 0:
                raise AssertionError(f"Expected verify_lockfile to reject banned vendor dir '{banned}'")
            tree_h = compute_tree_blake3_hex(vdir)
            lic_h = hashlib.sha256(lic.read_bytes()).hexdigest()
            (root / "third_party" / "third_party.lock.toml").write_text(
                f'schema_version = 1\n[[dependency]]\nname = "{banned}"\nupstream_version = "1.0"\n'
                f'spdx_license = "MIT"\nupstream_url = "https://example.invalid"\n'
                f'git_commit_sha1_40 = "{"a" * 40}"\nvendor_subdir = "{banned}"\n'
                f'vendor_path = "third_party/vendor/{banned}"\nlicense_file = "third_party/vendor/{banned}/LICENSE"\n'
                f'license_file_sha256 = "{lic_h}"\nsource_tree_blake3_256 = "{tree_h}"\n'
                f'first_phase = 1\nadapter_owner = "L0"\ncmake_options = []\n',
                encoding="utf-8",
            )
            if verify_lockfile(root, False, quiet=True) == 0:
                raise AssertionError(f"Expected verify_lockfile to reject banned [[dependency]] '{banned}'")

    # 1.4-R5d: Verbatim license text check (truncated license body must fail even when copyright line is present)
    with tempfile.TemporaryDirectory() as tmp:
        root = pathlib.Path(tmp)
        vdir = root / "third_party" / "vendor" / "zstd"
        vdir.mkdir(parents=True)
        lic = vdir / "LICENSE"
        full_lic = b"BSD License\nCopyright (c) Test\nFull verbatim clause text required.\n"
        lic.write_bytes(full_lic)
        tree_h = compute_tree_blake3_hex(vdir)
        lic_h = hashlib.sha256(full_lic).hexdigest()
        sha1 = "b" * 40
        base_lock = (
            f'schema_version = 1\n[[dependency]]\nname = "zstd"\nupstream_version = "1.0"\n'
            f'spdx_license = "BSD-3-Clause"\nupstream_url = "https://example.invalid"\n'
            f'git_commit_sha1_40 = "{sha1}"\nvendor_subdir = "zstd"\n'
            f'vendor_path = "third_party/vendor/zstd"\nlicense_file = "third_party/vendor/zstd/LICENSE"\n'
            f'license_file_sha256 = "{lic_h}"\nsource_tree_blake3_256 = "{tree_h}"\n'
            f'first_phase = 1\nadapter_owner = "L4"\ncmake_options = []\n'
        )
        lock = root / "third_party" / "third_party.lock.toml"
        lock.write_text(base_lock, encoding="utf-8")
        notices = root / "third_party" / "THIRD_PARTY_NOTICES.md"
        notices.write_text(f"zstd BSD-3-Clause {sha1} third_party/vendor/zstd/LICENSE\nCopyright (c) Test\n", encoding="utf-8")
        if verify_lockfile(root, False, quiet=True) == 0:
            raise AssertionError("Expected verify_lockfile to reject missing verbatim license text in THIRD_PARTY_NOTICES.md")
        valid_notices = f"zstd BSD-3-Clause {sha1} third_party/vendor/zstd/LICENSE\n" + full_lic.decode("utf-8")
        notices.write_text(valid_notices, encoding="utf-8")
        if verify_lockfile(root, False, quiet=True) != 0:
            raise AssertionError("Expected verify_lockfile to accept verbatim license text in THIRD_PARTY_NOTICES.md")

        # 1.4-R5c: [[data_asset]] positive, mismatched SHA-256, and missing notice checks
        (root / "third_party" / "data").mkdir(parents=True)
        asset = root / "third_party" / "data" / "sample.dat"
        asset.write_bytes(b"islwe-data-asset\n")
        alic = root / "third_party" / "data" / "LICENSE"
        alic.write_bytes(b"CC0-1.0\n")
        asha = compute_path_sha256_hex(asset)
        da_tpl = (
            '\n[[data_asset]]\nname = "sample_asset"\ncategory = "lexicon"\n'
            'spdx_license = "CC0-1.0"\nupstream_url = "https://example.invalid"\n'
            'upstream_version_or_commit = "1.0"\nrepo_path = "third_party/data/sample.dat"\n'
            'license_file = "third_party/data/LICENSE"\nsha256 = "{sha}"\n'
        )
        lock.write_text(base_lock + da_tpl.format(sha=asha), encoding="utf-8")
        if verify_lockfile(root, False, quiet=True) == 0:
            raise AssertionError("Expected verify_lockfile to reject [[data_asset]] missing from THIRD_PARTY_NOTICES.md")
        notices.write_text(valid_notices + "\nsample_asset\n", encoding="utf-8")
        if verify_lockfile(root, False, quiet=True) != 0:
            raise AssertionError("Expected verify_lockfile to accept valid [[data_asset]]")
        lock.write_text(base_lock + da_tpl.format(sha="0" * 64), encoding="utf-8")
        if verify_lockfile(root, False, quiet=True) == 0:
            raise AssertionError("Expected verify_lockfile to reject [[data_asset]] SHA-256 mismatch")

    print(f"OK: BLAKE3 self-test passed (empty={empty_got[:16]}..., 5121B={got_5121[:16]}...) + 10-family banlist, verbatim notice & data_asset tests passed.")


def verify_lockfile(repo_root: pathlib.Path, compute_only: bool, quiet: bool = False) -> int:
    lock_path = repo_root / "third_party" / "third_party.lock.toml"
    if not lock_path.is_file():
        if compute_only:
            zstd_dir = repo_root / "third_party" / "vendor" / "zstd"
            lic = zstd_dir / "LICENSE"
            print(f"zstd source_tree_blake3_256 = {compute_tree_blake3_hex(zstd_dir)}")
            print(f"zstd license_file_sha256 = {hashlib.sha256(lic.read_bytes()).hexdigest()}")
            return 0
        if not quiet:
            print(f"ERROR: Missing lockfile: {lock_path}", file=sys.stderr)
        return 1

    data = tomllib.loads(lock_path.read_text(encoding="utf-8"))
    errors: list[str] = []
    if data.get("schema_version") != 1:
        errors.append(f"third_party.lock.toml: schema_version must be 1, got {data.get('schema_version')!r}")

    deps = data.get("dependency", [])
    if not deps:
        errors.append("third_party.lock.toml declares zero [[dependency]] entries")

    required_fields = (
        "name",
        "spdx_license",
        "upstream_url",
        "upstream_version",
        "git_commit_sha1_40",
        "vendor_subdir",
        "vendor_path",
        "license_file",
        "license_file_sha256",
        "source_tree_blake3_256",
        "first_phase",
        "adapter_owner",
        "cmake_options",
    )
    declared_subdirs: set[str] = set()
    notices_path = repo_root / "third_party" / "THIRD_PARTY_NOTICES.md"
    notices_txt = notices_path.read_text(encoding="utf-8") if notices_path.is_file() else ""
    if not compute_only and not notices_txt:
        errors.append("Missing third_party/THIRD_PARTY_NOTICES.md")

    for idx, dep in enumerate(deps):
        missing = [f for f in required_fields if f not in dep]
        if missing:
            errors.append(f"dependency[{idx}]: missing required fields {missing}")
            continue
        name = str(dep["name"])
        name_l = name.lower()
        vsub = str(dep["vendor_subdir"])
        declared_subdirs.add(vsub)
        is_opt = bool(dep.get("optional_extension", False))
        if name_l in PROHIBITED_LIBS or vsub.lower() in PROHIBITED_LIBS:
            errors.append(f"{name}: explicitly excluded by §1.4")
        elif name_l not in ALLOWED_RING1_LIBS and not (is_opt and name_l in ALLOWED_OPTIONAL_RING1_LIBS):
            errors.append(f"{name}: not in §1.4 Ring-1 11-library allowlist")

        if dep["vendor_path"] != f"third_party/vendor/{vsub}":
            errors.append(f"{name}: vendor_path '{dep['vendor_path']}' != 'third_party/vendor/{vsub}'")

        vdir = repo_root / dep["vendor_path"]
        lfile = repo_root / dep["license_file"]
        if not vdir.is_dir():
            errors.append(f"{name}: missing vendor_path '{dep['vendor_path']}'")
            continue
        if not lfile.is_file():
            errors.append(f"{name}: missing license_file '{dep['license_file']}'")
            continue
        lic_bytes = lfile.read_bytes()
        actual_tree = compute_tree_blake3_hex(vdir)
        actual_lic_b3 = blake3_hex(lic_bytes)
        actual_lic_sha256 = hashlib.sha256(lic_bytes).hexdigest()
        if compute_only:
            print(f"{name} source_tree_blake3_256 = {actual_tree}")
            print(f"{name} license_file_sha256 = {actual_lic_sha256}")
            print(f"{name} license_file_blake3_256 = {actual_lic_b3}")
            continue
        if len(str(dep["git_commit_sha1_40"])) != 40:
            errors.append(f"{name}: git_commit_sha1_40 must be 40 hex chars")
        if actual_tree != dep["source_tree_blake3_256"]:
            errors.append(
                f"{name}: source_tree_blake3_256 mismatch (expected {dep['source_tree_blake3_256']}, got {actual_tree})"
            )
        if actual_lic_sha256 != dep["license_file_sha256"]:
            errors.append(
                f"{name}: license_file_sha256 mismatch (expected {dep['license_file_sha256']}, got {actual_lic_sha256})"
            )
        if "license_file_blake3_256" in dep and actual_lic_b3 != dep["license_file_blake3_256"]:
            errors.append(
                f"{name}: license_file_blake3_256 mismatch (expected {dep['license_file_blake3_256']}, got {actual_lic_b3})"
            )
        if notices_txt:
            notices_norm = notices_txt.replace("\r\n", "\n")
            for needle in (name, str(dep["spdx_license"]), str(dep["git_commit_sha1_40"]), str(dep["license_file"])):
                if needle not in notices_norm:
                    errors.append(f"{name}: '{needle}' missing from third_party/THIRD_PARTY_NOTICES.md")
            lic_text = lic_bytes.decode("utf-8", errors="replace").replace("\r\n", "\n").strip()
            if lic_text and lic_text not in notices_norm:
                errors.append(f"{name}: verbatim license text from '{dep['license_file']}' not mirrored in THIRD_PARTY_NOTICES.md")

    # Scan third_party/vendor/* for undeclared or banned vendor directories (§1.4.1)
    vendor_root = repo_root / "third_party" / "vendor"
    if not compute_only and vendor_root.is_dir():
        for entry in sorted(vendor_root.iterdir()):
            if entry.is_dir():
                if entry.name.lower() in PROHIBITED_LIBS:
                    errors.append(f"Undeclared/prohibited vendor directory present: third_party/vendor/{entry.name}")
                elif entry.name not in declared_subdirs:
                    errors.append(f"Undeclared vendor directory missing from third_party.lock.toml: third_party/vendor/{entry.name}")

    tools = data.get("build_tool", [])
    tool_fields = (
        "name",
        "role",
        "executable",
        "version_string",
        "platform",
        "sdk_or_package_version",
        "installer_script",
        "binary_or_installer_sha256",
        "linked_at_runtime",
    )
    for idx, tool in enumerate(tools):
        missing = [f for f in tool_fields if f not in tool]
        if missing:
            errors.append(f"build_tool[{idx}]: missing required fields {missing}")
            continue
        tname = f"{tool['name']}({tool['platform']})"
        if tool["linked_at_runtime"] is not False:
            errors.append(f"build_tool {tname}: linked_at_runtime must be false")
        sha = str(tool["binary_or_installer_sha256"])
        if len(sha) != 64:
            errors.append(f"build_tool {tname}: binary_or_installer_sha256 must be 64 hex chars")
        script_path = repo_root / str(tool["installer_script"])
        if not script_path.is_file():
            errors.append(f"build_tool {tname}: missing installer_script '{tool['installer_script']}'")
            continue
        script_txt = script_path.read_text(encoding="utf-8")
        for key in ("version_string", "binary_or_installer_sha256"):
            val = str(tool[key])
            if val not in script_txt:
                errors.append(f"build_tool {tname}: {key} ('{val}') not found in {tool['installer_script']}")

    # Verify optional [[data_asset]] entries (§1.4.1)
    data_assets = data.get("data_asset", [])
    asset_fields = (
        "name",
        "category",
        "spdx_license",
        "upstream_url",
        "upstream_version_or_commit",
        "repo_path",
        "license_file",
        "sha256",
    )
    for idx, asset in enumerate(data_assets):
        missing = [f for f in asset_fields if f not in asset]
        if missing:
            errors.append(f"data_asset[{idx}]: missing required fields {missing}")
            continue
        aname = str(asset["name"])
        rpath = repo_root / str(asset["repo_path"])
        lpath = repo_root / str(asset["license_file"])
        if not rpath.exists():
            errors.append(f"data_asset {aname}: missing repo_path '{asset['repo_path']}'")
            continue
        if not lpath.is_file():
            errors.append(f"data_asset {aname}: missing license_file '{asset['license_file']}'")
            continue
        actual_sha = compute_path_sha256_hex(rpath)
        if not compute_only and actual_sha != asset["sha256"]:
            errors.append(f"data_asset {aname}: sha256 mismatch (expected {asset['sha256']}, got {actual_sha})")
        if notices_txt and aname not in notices_txt:
            errors.append(f"data_asset {aname}: not mirrored in third_party/THIRD_PARTY_NOTICES.md")

    if errors:
        if not quiet:
            for e in errors:
                print(f"FAIL: {e}", file=sys.stderr)
        return 1
    if not compute_only and not quiet:
        print(
            f"OK: verified {len(deps)} dependency, {len(tools)} build_tool, and {len(data_assets)} data_asset "
            f"entries in third_party.lock.toml."
        )
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo-root", type=pathlib.Path, default=pathlib.Path(__file__).resolve().parent.parent)
    ap.add_argument("--self-test", action="store_true", help="Run built-in BLAKE3-256 KATs")
    ap.add_argument("--compute", action="store_true", help="Print BLAKE3-256 hashes for lockfile generation")
    args = ap.parse_args()
    if args.self_test:
        self_test()
    return verify_lockfile(args.repo_root.resolve(), args.compute)


if __name__ == "__main__":
    sys.exit(main())
