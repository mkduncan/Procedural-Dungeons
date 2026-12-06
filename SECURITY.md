# Security Policy

## Supported Versions

Security fixes are applied to the latest `main` branch and current `2.x` releases.

| Version | Supported |
| :--- | :--- |
| `2.2.x` / `main` | Yes |
| `2.1.x` | Security fixes via upgrade to `2.2.x` |
| `<= 2.0.x` | No |

## Threat Model & Hardening Boundaries

Although Procedural-Dungeons (ISLWE) is an offline-first single-player engine with zero network clients, it parses untrusted binary and text files at three explicit trust boundaries:

1. **Save containers (`.islwe`):** Bounded by `ParserLimits` (`max_directory_entries`, `max_record_raw_bytes`, LZ decompression expansion caps) and verified with CRC32C and BLAKE3 checksums in `islwe_persistence`.
2. **Content packages (`.islwepak`):** Verified against a full-archive BLAKE3 digest and path-sandboxed by `islwe::world::validate_sandboxed_pak_path` (rejecting path traversal `..`, absolute paths, drive prefixes, null bytes, and executable extensions).
3. **Loopback QA automation server (`apps/game/loopback_server.cpp`):** Disabled by default (`--input-listen [port]` required) and strictly bound to `127.0.0.1` (`INADDR_LOOPBACK`) only.

## Reporting a Vulnerability

Please **do not** open a public GitHub issue for security vulnerabilities (such as memory corruption on crafted `.islwe`/`.islwepak` files, LZ decompression bombs, or sandbox escapes).

Instead, report privately through **GitHub Security Advisories** ("Security" tab -> "Report a vulnerability") on `mkduncan/Procedural-Dungeons`. Include:

- A minimal reproducer (crafted file, seed, or CLI command).
- The build preset (`determinism`, `dev`, or `sanitizer`), compiler, and OS.
- Any ASan/UBSan stack trace if available.

We aim to acknowledge reports within 7 days and coordinate a fix and disclosure timeline once reproduced.
