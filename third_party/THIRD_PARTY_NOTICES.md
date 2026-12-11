# Third-Party Notices

ISLWE maintains a strict Two-Ring dependency architecture (§1.4):

- **Ring 0:** First-party ISO C++23 kernel (`L0_core`, `L1_math`, `L1_config`, `L3_world`, `L4_generation`, `L5_simulation`, `L6_audio` DSP core, and `.islwe` core framing).
- **Ring 1:** Permissively licensed, statically linked vendored dependencies isolated strictly behind project-owned adapters and verified offline at configure time against `third_party/third_party.lock.toml`.

---

## 1. Zstandard (`zstd` `1.5.7`)

- **SPDX License:** `BSD-3-Clause`
- **Upstream Repository:** `https://github.com/facebook/zstd`
- **Pinned Git Commit:** `f8745da6ff1ad1e7bab384bd1f9d742439278e99` (`v1.5.7`)
- **Ring-1 Adapter Owner:** `libs/L4_persistence` (`src/zstd_codec.cpp` only, `codec_id = 3` / bounded window)
- **License File:** `third_party/vendor/zstd/LICENSE`

```text
BSD License

For Zstandard software

Copyright (c) Meta Platforms, Inc. and affiliates. All rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

 * Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.

 * Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

 * Neither the name Facebook, nor Meta, nor the names of its contributors may
   be used to endorse or promote products derived from this software without
   specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

---

## 2. `meshoptimizer` (`1.3`)

- **SPDX License:** `MIT`
- **Upstream Repository:** `https://github.com/zeux/meshoptimizer`
- **Pinned Git Commit:** `9e1f07b159d3cb777f1c67ed31fc11fd117986f4` (`v1.3`)
- **Ring-1 Adapter Owner:** `libs/L2_geometry` (`src/cluster_dag.cpp` only; meshlet partitioning & QEM hierarchy simplification)
- **License File:** `third_party/vendor/meshoptimizer/LICENSE.md`

```text
MIT License

Copyright (c) 2016-2026 Arseny Kapoulkine

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

---

## 3. Build-Time Shader Compiler (`KhronosGroup/glslang` `16.7.0` & LunarG Vulkan SDK `1.4.363.1`, Never Linked)

- **SPDX License:** `BSD-3-Clause AND Apache-2.0`
- **Upstream Repository:** `https://github.com/KhronosGroup/glslang`
- **Pinned Linux x64 / ARM64 Version:** `16.7.0` (`scripts/install_pinned_glslang.sh`, verified against `third_party/third_party.lock.toml`)
- **Pinned Windows x64 SDK:** `LunarG Vulkan SDK 1.4.363.1` (`linked_at_runtime = false`, verified against `third_party/third_party.lock.toml`)
- **Linkage Status:** Offline SPIR-V build tool only (`glslangValidator`, `linked_at_runtime = false`); zero runtime/static dependency in engine libraries or shipping binaries.
