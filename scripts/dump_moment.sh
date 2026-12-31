#!/usr/bin/env bash
# Experiment, never merged: the seeds of fuzz_moment, made with the libraries of the build, printed as base64
set -euo pipefail
O=$(mktemp -d); mkdir -p "$O/seeds"; INC=""
for d in libs/*/include libs/*/types_include libs/*/src; do [ -d "$d" ] && INC="$INC -I$d"; done
for d in third_party/vendor/*/include; do INC="$INC -isystem $d"; done
sed -n '/^namespace {/,/^} \/\/ namespace$/p' tests/islwe_tests/moment_in_saves.cpp > "$O/body.inc"
cat > $O/m.cpp <<C
#include "play_moment.hpp"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <memory>
#include <utility>
using namespace islwe;
#include "$O/body.inc"
int main(int, char** v) {
    const auto put = [&](const char* name, const std::vector<std::uint8_t>& b) {
        std::ofstream(std::string(v[1]) + "/" + name, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    };
    const auto w = runtime::serialize_moment(one_of_each());
    put("one_of_each.bin", w); put("empty.bin", runtime::serialize_moment({}));
    const auto r = runtime::deserialize_moment({}, w);
    std::printf("%zu bytes, read %d %s, same %d\n", w.size(), int(r.has_value()), r ? "" : r.error().message.c_str(), int(r && runtime::serialize_moment(*r) == w));
    std::size_t cuts = 0, other = 0, wrong = 0;
    for (std::size_t n = 0; n < w.size(); ++n) cuts += runtime::deserialize_moment({}, std::span(w).first(n)).has_value();
    for (std::size_t i = 0; i < w.size(); ++i) for (unsigned b = 0; b < 8; ++b) {
        auto bad = w; bad[i] ^= std::uint8_t(1u << b);
        const auto m = runtime::deserialize_moment({}, bad);
        if (!m) continue;
        ++other; if (runtime::serialize_moment(*m) != bad) { ++wrong; if (wrong < 5) std::printf("byte %zu bit %u\n", i, b); }
    }
    std::printf("cuts read %zu, others %zu, wrong %zu\n", cuts, other, wrong);
}
C
LIBS=$({ find "$PWD/build" "$HOME/.cache/islwe-vendor" -name "*.a" 2>/dev/null || true; })
g++-14 -std=c++23 -O1 -DISLWE_VERSION_STRING='"x"' -DISLWE_VERSION_MAJOR=3 -DISLWE_VERSION_MINOR=0 -DISLWE_VERSION_PATCH=0 -DISLWE_BUILD_DETERMINISM=1 $INC "$O/m.cpp" -Wl,--start-group $LIBS -Wl,--end-group -lpthread -ldl -o "$O/m"
"$O/m" "$O/seeds"
for f in "$O"/seeds/*; do echo "SEED $(basename "$f") $(base64 -w0 "$f")"; done
