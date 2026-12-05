#!/usr/bin/env bash
# RecompLauncher for PS5 - Render the app on the host (Mesa surfaceless EGL) to PNG.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
#
# usage: tools/host-snapshots.sh [output dir] [data root] [import root]
#
# Builds the platform-neutral part of the app for the PC and runs
# host/rl_preview.cpp: the real catalog and installs, scripted buttons, PNGs.

set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/tools/ninja-build.sh"
cxx=$(command -v "${HOST_CXX:-clang++}")
cc=$(command -v "${HOST_CC:-clang}")
build="$root/build/host-snapshots"
ninja_begin "$build/build.ninja"

# Everything under src/ except the console platform layer and entry point.
sources=("$root/host/rl_preview.cpp" "$root/host/platform_host.cpp")
while IFS= read -r -d '' source; do
    sources+=("$source")
done < <(find "$root/src" -type f \( -name '*.cpp' -o -name '*.c' \) \
    ! -path "$root/src/platform/*" ! -path "$root/src/runtime/*" ! -name main.cpp -print0 | sort -z)

read -r -a curl_flags <<< "$(pkg-config --cflags libcurl)"
read -r -a curl_libs <<< "$(pkg-config --libs libcurl)"
objects=()
for source in "${sources[@]}"; do
    relative=${source#"$root/"}
    object="$build/obj/${relative//\//_}.o"
    if [[ $source == *.c ]]; then
        ninja_inputs=("$source" "$cc")
        ninja_edge CC "$object" "${compiler_cache[@]}" "$cc" -std=c11 -O2 -w -I"$root/src" \
            -MD -MF "$object.d" -c "$source" -o "$object"
    else
        ninja_inputs=("$source" "$cxx")
        ninja_edge CXX "$object" "${compiler_cache[@]}" "$cxx" -std=c++20 -O2 -Wall -Wextra -fno-exceptions \
            -DGL_GLEXT_PROTOTYPES=1 -I"$root/src" -I"$root/host" "${curl_flags[@]}" -MD -MF "$object.d" \
            -c "$source" -o "$object"
    fi
    objects+=("$object")
done
ninja_inputs=("${objects[@]}")
ninja_edge LINK "$build/rl_preview" "$cxx" "${objects[@]}" "${curl_libs[@]}" -lz -lEGL -lGL -lm -pthread \
    -o "$build/rl_preview"
if ! ninja_run >"$build/build.log" 2>&1; then
    grep -E 'error|FAILED' -A6 "$build/build.log" | head -80 >&2
    exit 1
fi
grep -E 'warning' -A4 "$build/build.log" | head -40 >&2 || true

# usage: tools/host-snapshots.sh [output dir] [data root] [import root]
output=${1:-"$root/build/snapshots"}
data=${2:-"$root/build/preview-data"}
import=${3:-"$root/build/preview-import"}
mkdir -p "$output" "$data" "$import"
EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe \
    "$build/rl_preview" "$root/assets" "$output" "$data" "$import"
