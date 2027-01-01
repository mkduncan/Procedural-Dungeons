#!/usr/bin/env bash
# Experiment, never merged: rock_hash.sh <root of a checkout> <build folder> <out> <fixtures>: old saves in that program.
# The test comes from the branch of the work; its first part needs nothing that is new there.
set -euo pipefail
R=$(cd "$1" && pwd); INC=""
for d in "$R"/libs/*/include "$R"/libs/*/types_include "$R"/tests/islwe_tests; do [ -d "$d" ] && INC="$INC -I$d"; done
for d in "$R"/third_party/vendor/*/include; do INC="$INC -isystem $d"; done
INC="$INC -isystem $(dirname "$(find "$2" -type d -name generated_tables | head -1)")/generated_tables"
LIBS=$({ find "$2" "$HOME/.cache/islwe-vendor" -name "*.a" 2>/dev/null || true; })
T=$(mktemp -d)/rock_hash.cpp
sed '/^\/\/ --- What follows needs/,$d' "$RUNNER_TEMP/x/worlds_keep_their_generator.cpp" > "$T"
grep -q WorldSource "$R/libs/L8_runtime/include/infinite_world.hpp" || sed -i 's/st(\*w, 0u/st(w->Omega.master_seed, 0u/' "$T"
cat "$RUNNER_TEMP/x/rock_hash_main.cpp" >> "$T"
g++-14 -std=c++23 -O2 -ffp-contract=off -DISLWE_TEST_FIXTURES_DIR="\"$4\"" -DISLWE_VERSION_STRING='"x"' -DISLWE_VERSION_MAJOR=3 -DISLWE_VERSION_MINOR=0 -DISLWE_VERSION_PATCH=0 $INC "$T" -Wl,--start-group $LIBS -Wl,--end-group -lpthread -ldl -o "$3"
