#!/usr/bin/env bash
# RecompLauncher for PS5 - Copy the built app folder to the console over FTP with curl.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# usage: tools/deploy-curl.sh <console address> [ftp port]
#
# tools/deploy.sh stops on zftpd, which answers 550 when asked to delete a
# file that isn't there. This uploads each file as is, sce_sys/param.json
# last (ShadowMountPlus takes a folder with a param.json as finished), then
# sets the execute bit on the programs: without it the console refuses to
# start the title (0x80aa001a, errno 13).

set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
host=${1:?usage: tools/deploy-curl.sh <console address> [ftp port]}
port=${2:-2120}
title=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["titleId"])' "$root/sce_sys/param.json")
app="$root/dist/$title"
[[ -f $app/eboot.bin ]] || { echo "build the app first (make app)" >&2; exit 2; }
base="ftp://$host:$port/data/homebrew/$title"

cd "$app"
mapfile -t files < <(find . -type f ! -path ./sce_sys/param.json | sed 's|^\./||' | LC_ALL=C sort)
files+=("sce_sys/param.json")
for file in "${files[@]}"; do
    printf '==> %s\n' "$file"
    curl -sS --ftp-create-dirs -T "$file" "$base/$file"
done
for program in eboot.bin lapy.elf sce_module/*.prx; do
    [[ -f $program ]] || continue
    curl -sS -o /dev/null -Q "SITE CHMOD 777 /data/homebrew/$title/$program" "$base/"
done
printf 'Deployed %s to %s\n' "$title" "$host"
