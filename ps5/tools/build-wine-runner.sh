#!/usr/bin/env bash
# RecompLauncher for PS5 - Build the Windows game runner that ships inside the app.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# usage: tools/build-wine-runner.sh <output dir>
#
# RecompLauncher runs a recomp's Windows build itself, with prospero-win
# (Wine for PS5, LGPL-2.1-or-later): its title program, built here for
# RecompLauncher's title ID, is started with "profile=<id>" and runs that game
# in Wine; when the game ends it starts /app0/eboot.bin again, which is
# RecompLauncher. The Wine and Mesa runtime it loads comes from the same
# prospero-win release, so program and runtime always match.
#
# Writes to <output dir>:
#   wine-runner.bin        the runner, signed for the console
#   win/                   Wine and Mesa/Zink from the release
#   prospero-win-LICENSES/ the release's licence texts
#
# PW_RUNTIME_OVERLAY=<dir>: files laid over win/ after the release's, in the
# same layout (wine/lib/wine/x86_64-unix/ntdll.prx, ...). For Wine modules
# rebuilt from a prospero-win fork with tools/build_wine_ps5.sh, until the
# change is in a release.

set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=${1:?usage: tools/build-wine-runner.sh <output dir>}

tag=v0.3.0
commit=404cac6ebbb236d2486d2796fd28b9bd39f2caa6
release_url="https://github.com/mpereiraesaa/prospero-win/releases/download/$tag/prospero-win-$tag.zip"
release_sha256=b17c5daf19e5053edfbc1ce2588db403ae553592cced39ca92a337bfe1f8eb41
# Wine's data on the console: profiles/, prefixes/ and logs/ of RecompLauncher's
# own, apart from a separately installed prospero-win.
data_root=/data/recomplauncher/wine

title_id=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["titleId"])' "$root/sce_sys/param.json")
deps="$root/.deps/prospero-win"
source="$deps/source-$tag"
mkdir -p "$deps" "$out"

if [[ ! -d $source/.git ]]; then
    git clone -q --filter=blob:none --no-checkout https://github.com/mpereiraesaa/prospero-win "$source"
fi
git -C "$source" fetch -q origin "$commit" 2>/dev/null || true
git -C "$source" checkout -q --detach "$commit"
[[ $(git -C "$source" rev-parse HEAD) == "$commit" ]] || { echo "prospero-win pin check failed" >&2; exit 2; }

# The /data helper: one Lapy build for this exact title serves RecompLauncher
# and the runner (same protocol, bb02c4aa...).
helper="$root/build/lapy-helper/$title_id"
[[ -f $helper/lapy.elf ]] || python3 "$root/tools/build-lapy-helper.py" "$title_id" "$helper"

# prospero-win's build fetches a helper from a GitHub release. This copy of its
# script takes RecompLauncher's instead and changes nothing else; it lives
# untracked in the checkout so its paths resolve as the original's do.
script="$source/tools/.build_native_recomplauncher.sh"
python3 - "$source/tools/build_native.sh" "$script" <<'PY'
import sys
text = open(sys.argv[1]).read()
fetch = '''python3 "$root/tools/fetch_lapy_helper.py" \\
    --repo mpereiraesaa/PS5-Lapy-JB-Daemon --tag "$lapy_release" \\
    --sha256 "$lapy_elf_sha256" --out "$helper_download"'''
local = '''cp "$RL_LAPY_DIR/lapy.elf" "$RL_LAPY_DIR/lapy-manifest.json" "$helper_download/"
printf '{"source": "recomplauncher-local"}\\n' > "$helper_download/release.json"'''
if text.count(fetch) != 1:
    raise SystemExit("prospero-win's build script changed: the helper fetch was not found once")
open(sys.argv[2], "w").write(text.replace(fetch, local))
PY
chmod +x "$script"
# The runner finds its runtime, and RecompLauncher to go back to, under /app0
# or the sandbox's view of it at /mnt/sandbox/<title>_000/app0. Elevated it
# can't see /app0, and the console numbers the sandbox per launch (_002,
# _004 seen on 13.60), so the app's real folder under /data/homebrew is added
# to both lists. Patched for the build only; the checkout is put back after.
main_c="$source/native/wine64_main.c"
python3 - "$main_c" <<'PY'
import sys
path = sys.argv[1]
text = open(path).read()
pairs = [
    ('static const char *const runtime_roots[] = { "/app0", PW_SANDBOX_APP0 };',
     'static const char *const runtime_roots[] = { "/app0", PW_SANDBOX_APP0, ("/data/homebrew/" PW_TITLE_ID) };'),
    ('static const char *const eboots[] = { "/app0/eboot.bin", PW_SANDBOX_APP0 "/eboot.bin" };',
     'static const char *const eboots[] = { "/app0/eboot.bin", PW_SANDBOX_APP0 "/eboot.bin",\n'
     '                                          ("/data/homebrew/" PW_TITLE_ID "/eboot.bin") };'),
]
for old, new in pairs:
    if text.count(old) != 1:
        raise SystemExit("prospero-win's wine64_main.c changed: a path list was not found once")
    text = text.replace(old, new)
open(path, "w").write(text)
PY
trap 'git -C "$source" checkout -q -- native/wine64_main.c' EXIT
RL_LAPY_DIR="$helper" PW_TITLE_ID="$title_id" PW_LAPY_RELEASE=recomplauncher-local \
    PW_DATA_ROOT="$data_root" bash "$script"
cp "$source/dist/$title_id/eboot.bin" "$out/wine-runner.bin"

# The runtime from the release the runner was tagged with.
archive="$deps/prospero-win-$tag.zip"
if [[ ! -f $archive ]] || ! sha256sum --check --status <<<"$release_sha256  $archive"; then
    curl -fL --retry 3 -o "$archive.part" "$release_url"
    mv "$archive.part" "$archive"
fi
sha256sum --check --status <<<"$release_sha256  $archive" || { echo "prospero-win release checksum mismatch" >&2; exit 2; }
runtime="$deps/runtime-$tag"
if [[ ! -d $runtime/win ]]; then
    rm -rf "$runtime.part"
    mkdir -p "$runtime.part"
    unzip -q "$archive" 'PPSA99995/win/*' 'PPSA99995/LICENSES/*' 'PPSA99995/LICENSE' \
        'PPSA99995/THIRD_PARTY.md' 'PPSA99995/SOURCES.txt' -d "$runtime.part"
    mv "$runtime.part/PPSA99995" "$runtime.part/app"
    mv "$runtime.part" "$runtime"
fi
rm -rf "$out/win" "$out/prospero-win-LICENSES"
cp -a "$runtime/app/win" "$out/win"
overlay=${PW_RUNTIME_OVERLAY:-}
if [[ -n $overlay ]]; then
    [[ -d $overlay ]] || { echo "PW_RUNTIME_OVERLAY is not a folder: $overlay" >&2; exit 2; }
    cp -a "$overlay/." "$out/win/"
    echo "Laid $overlay over win/"
fi
mkdir -p "$out/prospero-win-LICENSES"
cp -a "$runtime/app/LICENSES/." "$runtime/app/LICENSE" "$runtime/app/THIRD_PARTY.md" "$runtime/app/SOURCES.txt" \
    "$out/prospero-win-LICENSES/"
printf 'Built %s/wine-runner.bin (prospero-win %s for %s, data %s) and win/\n' "$out" "$tag" "$title_id" "$data_root"
