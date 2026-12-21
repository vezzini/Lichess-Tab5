#!/usr/bin/env bash
# Flash a published release onto a Tab5 over USB: the bootloader, the
# partition table, the OTA data and the signed app, as the release has them.
# Afterwards the Tab5 takes later releases from "Updates" in the menu. The
# settings (Wi-Fi, the lichess token, saved games) are kept: NVS and the
# storage partition are not written.
#
#   tools/flash_release.sh v0.7.0 [/dev/ttyACM0]
#
# Needs the GitHub CLI and esptool (pip install esptool).
set -euo pipefail

tag=${1:?usage: tools/flash_release.sh v1.2.3 [port]}
port=${2:-/dev/ttyACM0}
repo=${REPO:-vezzini/Lichess-Tab5}

draft=$(gh release view "$tag" -R "$repo" --json isDraft -q .isDraft)
[ "$draft" = false ] || { echo "$tag is still a draft: sign it first (tools/sign_release.sh)"; exit 1; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
gh release download "$tag" -R "$repo" -D "$tmp" \
    -p lichess_tab5.bin -p bootloader.bin -p partition-table.bin -p ota_data_initial.bin -p flash_args
cd "$tmp"
# flash_args names the files with the build's folders: keep the names only.
sed -E 's#[^ ]*/##' flash_args > args
esptool.py --chip esp32p4 -p "$port" --before default_reset --after hard_reset write_flash @args
