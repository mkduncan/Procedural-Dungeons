# Security Policy

## Supported Versions

Security fixes are applied to the latest `main` branch and current `3.7.x` / `3.6.x` / `3.5.x` / `3.4.x` / `3.3.x` / `3.2.x` / `3.1.x` / `3.0.x` releases.

| Version | Supported |
| :--- | :--- |
| `3.7.x` / `main` | Yes |
| `3.6.x` | Security fixes via upgrade to `3.7.x` |
| `3.5.x` | Security fixes via upgrade to `3.7.x` |
| `3.4.x` | Security fixes via upgrade to `3.7.x` |
| `3.3.x` | Security fixes via upgrade to `3.7.x` |
| `3.2.x` | Security fixes via upgrade to `3.7.x` |
| `3.1.x` | Security fixes via upgrade to `3.7.x` |
| `3.0.x` | Security fixes via upgrade to `3.7.x` |
| `2.3.x` | Security fixes via upgrade to `3.7.x` |
| `<= 2.2.x` | No |

## Threat Model & Hardening Boundaries

Although Procedural-Dungeons (ISLWE) is an offline-first single-player engine with zero network clients, it parses untrusted binary and text files at four explicit trust boundaries:

1. **Save containers (`.islwe`):** Bounded by `ParserLimits` (`max_directory_entries = 262,144`, `max_record_raw_bytes = 64 MiB`, `max_record_payload_bytes = 68 MiB`, `max_decompression_ratio = 64`), vendored `zstd 1.5.7` bounded-window decoding (`windowLog <= 22`, 4 MiB max), subtraction-safe 64-bit offset/length validation, enum and pre-allocation bounds checks, and CRC32C + BLAKE3-256 corruption detection in `islwe_persistence`. Note that unkeyed CRC32C/BLAKE3 checksums detect accidental corruption, not a malicious editor who recomputes checksums.
2. **Content packages (`.islwepak`):** Verified against a full-archive BLAKE3-256 digest, bounded by `ParserLimits` (`max_pak_file_bytes = 256 MiB`, `max_directory_entries`, `max_record_raw_bytes`, `max_record_payload_bytes`) with subtraction-safe cursor checks, symlink-escape rejection during packing, and path sandboxing by `islwe::world::validate_sandboxed_pak_path` (rejecting path traversal `..`, absolute paths, drive prefixes, colons/streams, NUL bytes, and executable extensions).
3. **Replay logs (`ISLWE-REPLAY-V4` JSON):** Bounded by `ParserLimits` (`max_json_bytes = 16 MiB`, `max_json_depth = 64`), strict RFC 3629 UTF-8 validation, strict schema type checking, `end_tick <= 86,400,000` (<= `1,000,000` steps), `commands <= 100,000`, `checkpoints <= 10,000`, and unkeyed BLAKE3-256 integrity verification (`session_blake3`) in `islwe_simulation`.
4. **Loopback QA automation server (`libs/L8_runtime/src/loopback_server.cpp`):** Disabled by default (`--input-listen <1..65535>` required), strictly bound to `127.0.0.1` (`INADDR_LOOPBACK`) with `SO_EXCLUSIVEADDRUSE` on Windows, `MSG_NOSIGNAL` / `SO_NOSIGPIPE` on POSIX, a `64 KiB` per-client receive buffer cap (disconnecting on overflow), a `256 KiB` queued reply cap, and immediate disconnect on hard socket errors.

## Fuzzing

Optional libFuzzer harnesses live under `tests/fuzz/` (`-DISLWE_BUILD_FUZZERS=ON` with Clang):

- `fuzz_container_v2` — `.islwe` V2/V3 container (`"IWR2"`/`"IWR3"`), superblock, directory, `WLD2`–`WLD5`, `zstd_decompress`, `UPGX`, and `EventStub` parsers
- `fuzz_lz_block` — `lz_block_decompress` and `framed_lz_block_decompress`
- `fuzz_utf8_json` — RFC 3629 UTF-8, canonical JSON, and TOML parsers
- `fuzz_replay_json` — `ReplaySession::from_json_verified`
- `fuzz_islwepak` — `verify_islwepak_bytes`
- `fuzz_population` — creatures, things and heaps of rubble in a save (`"PPL1"`)
- `fuzz_moment` — the moment of play in a save (`"PMT1"`)
- `fuzz_local_path` — no parser: the creatures' local search must give the same way through blocks as through single cells

## Reporting a Vulnerability

Please **do not** open a public GitHub issue for security vulnerabilities (such as memory corruption on crafted `.islwe`/`.islwepak`/replay files, LZ decompression bombs, DoS loops, or sandbox escapes).

Instead, report privately through **GitHub Security Advisories** ("Security" tab -> "Report a vulnerability") on `mkduncan/Procedural-Dungeons`. Include:

- A minimal reproducer (crafted file, seed, or CLI command).
- The build preset (`determinism`, `dev`, or `sanitizer`), compiler, and OS.
- Any ASan/UBSan stack trace if available.

We aim to acknowledge reports within 7 days and coordinate a fix and disclosure timeline once reproduced.
