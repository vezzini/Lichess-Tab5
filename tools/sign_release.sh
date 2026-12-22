#!/usr/bin/env bash
# Sign a draft release's firmware with the release key on the YubiKey, check
# the signature, upload the signed file in place of the unsigned one, make
# the single-file image for M5Burner and web flashers (lichess_tab5_full.bin:
# bootloader, partition table, OTA data and the signed app, to flash at 0x0)
# and publish the release. The release workflow (.github/workflows/release.yml)
# makes the draft when a tag "v1.2.3" is pushed.
#
#   tools/sign_release.sh v0.7.0
#
# Needs, on the computer the YubiKey is plugged into:
#   - the GitHub CLI, signed in (gh auth login)
#   - Python with esptool and python-pkcs11: pip install esptool python-pkcs11
#   - Yubico's PKCS#11 module, libykcs11 (yubico-piv-tool: brew install
#     yubico-piv-tool, or apt install ykcs11)
# The key is the one in the YubiKey's PIV slot 9c (docs/releasing.md); its
# public half is firmware/release_key.pem. You type the PIV
# PIN and touch the key once.
#
# Settings (environment): REPO (default vezzini/Lichess-Tab5), PKCS11_LIB
# (found by itself in the usual places), SLOT (the PKCS#11 slot, default 0),
# KEY_LABEL (default "Private key for Digital Signature", slot 9c).
set -euo pipefail

tag=${1:?usage: tools/sign_release.sh v1.2.3}
repo=${REPO:-vezzini/Lichess-Tab5}
here=$(cd "$(dirname "$0")/.." && pwd)
pub="$here/firmware/release_key.pem"
key_label=${KEY_LABEL:-Private key for Digital Signature}
pub_label=${key_label/Private key/Public key}

[ -f "$pub" ] || { echo "no $pub: make the release key first (docs/releasing.md)"; exit 1; }
lib=${PKCS11_LIB:-}
if [ -z "$lib" ]; then
    for f in /opt/homebrew/lib/libykcs11.dylib /usr/local/lib/libykcs11.dylib \
             /usr/lib/x86_64-linux-gnu/libykcs11.so /usr/lib/aarch64-linux-gnu/libykcs11.so \
             /usr/lib/libykcs11.so /usr/local/lib/libykcs11.so; do
        [ -f "$f" ] && { lib=$f; break; }
    done
fi
[ -n "$lib" ] || { echo "libykcs11 not found: install yubico-piv-tool, or set PKCS11_LIB"; exit 1; }
command -v espsecure.py >/dev/null || { echo "espsecure.py not found: pip install esptool python-pkcs11"; exit 1; }

draft=$(gh release view "$tag" -R "$repo" --json isDraft -q .isDraft)
[ "$draft" = true ] || { echo "$tag is not a draft release (already published?)"; exit 1; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
gh release download "$tag" -R "$repo" -D "$tmp" \
    -p lichess_tab5.bin -p bootloader.bin -p partition-table.bin -p ota_data_initial.bin -p flash_args

# No PIN in the file: espsecure asks for it.
cat > "$tmp/hsm.ini" <<EOF
[hsm_config]
pkcs11_lib = $lib
slot = ${SLOT:-0}
label = $key_label
label_pubkey = $pub_label
EOF

echo "Signing $tag: type the YubiKey's PIV PIN, then touch the key when it blinks."
espsecure.py sign_data --version 2 --hsm --hsm-config "$tmp/hsm.ini" --pub-key "$pub" \
    --output "$tmp/signed.bin" "$tmp/lichess_tab5.bin"
espsecure.py verify-signature --version 2 --keyfile "$pub" "$tmp/signed.bin"

mv "$tmp/signed.bin" "$tmp/lichess_tab5.bin"

# One image from offset 0, with the signed app in it. flash_args names the
# files with the build's folders: keep the names only. It writes no NVS or
# storage partition, so flashing it keeps the settings unless the tool erases
# the whole flash first (M5Burner has an option for that: leave it off).
(cd "$tmp" && sed -E 's#[^ ]*/##' flash_args > args &&
    esptool.py --chip esp32p4 merge_bin -o lichess_tab5_full.bin @args)
# The app in the image must be the signed file, byte for byte.
app_off=$(awk '$2 ~ /(^|\/)lichess_tab5\.bin$/ {print $1}' "$tmp/flash_args")
size=$(stat -c %s "$tmp/lichess_tab5.bin" 2>/dev/null || stat -f %z "$tmp/lichess_tab5.bin")
cmp -s <(tail -c +$((app_off + 1)) "$tmp/lichess_tab5_full.bin" | head -c "$size") "$tmp/lichess_tab5.bin" \
    || { echo "the signed app is not intact in lichess_tab5_full.bin: nothing uploaded"; exit 1; }

gh release upload "$tag" -R "$repo" --clobber "$tmp/lichess_tab5.bin" "$tmp/lichess_tab5_full.bin"
gh release edit "$tag" -R "$repo" --draft=false --notes "Signed with the release key."
echo "$tag is signed and published. Edit its notes on GitHub: the Tab5 shows them."
