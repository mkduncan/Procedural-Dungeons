#!/usr/bin/env bash
# Experiment, never merged: save_cost.sh <root of a checkout> <build folder> <out>
set -euo pipefail
R=$(cd "$1" && pwd); INC=""
for d in "$R"/libs/*/include "$R"/libs/*/types_include; do [ -d "$d" ] && INC="$INC -I$d"; done
for d in "$R"/third_party/vendor/*/include; do INC="$INC -isystem $d"; done
LIBS=$(find "$2" "$HOME/.cache/islwe-vendor" -name '*.a' 2>/dev/null)
g++-14 -std=c++23 -O2 $INC scripts/save_cost.cpp -Wl,--start-group $LIBS -Wl,--end-group -lpthread -ldl -o "$3"
