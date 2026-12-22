# Releases and OTA updates

"Updates" in the Tab5's menu offers the latest release of this repository
(set by `TAB5_UPDATE_REPO` in menuconfig) and installs its
`lichess_tab5.bin` over Wi-Fi. The Tab5 installs it only if it is signed
with a key that also signed the firmware it runs now. The release key is an
ECDSA P-256 key that never leaves a YubiKey.

There is no secure boot and no eFuse is burned: any Tab5 can still be
flashed over USB with any build, signed or not. Signing only decides which
updates a Tab5 takes over the air.

- Local builds (`idf.py build`) are not signed. They run, but take no
  updates ("this firmware is not a signed release").
- Releases are signed. A Tab5 flashed with one over USB
  (`tools/flash_release.sh`) then takes later releases from the menu.
- After an update, the new version must run for 20 s before it is kept: if
  it crashes or hangs before that, the Tab5 goes back to the version before
  (rollback).

## Once: the release key on the YubiKey

On the computer the YubiKey is plugged into, with
[YubiKey Manager](https://www.yubico.com/support/download/yubikey-manager/)
(`ykman`) and `yubico-piv-tool` installed:

1. Check the PIV slot 9c is free (this would overwrite a key in it):
   `ykman piv info`. If 9c is taken, use a retired slot such as 82 below and
   set `KEY_LABEL="Private key for Retired Key 1"` when signing.
2. If the PIV PIN and management key are still the factory ones (PIN
   123456), change them:
   `ykman piv access change-pin` and
   `ykman piv access change-management-key --generate --protect`.
3. Make the key on the YubiKey, needing the PIN and a touch for every
   signature, and save its public half:

   ```sh
   ykman piv keys generate --algorithm ECCP256 --pin-policy ALWAYS --touch-policy ALWAYS 9c release_key.pem
   ykman piv certificates generate --subject "CN=TabChess release" 9c release_key.pem
   ```

   (The certificate is only there so the PKCS#11 module shows the key.)
4. Put `release_key.pem` at `firmware/release_key.pem` and commit it: it
   is the public key, and the signing script checks every signature with it.

Losing the YubiKey means no more updates over the air: make a new key, and
flash a release signed with it over USB once.

## Each release

1. Set the version in `firmware/version.txt` (say `0.7.0`), commit, push.
2. Tag it and push the tag: `git tag v0.7.0 && git push origin v0.7.0`.
   The release workflow builds the firmware (without Wi-Fi password or
   token: those stay on the Tab5) and makes a draft release with it.
3. Sign and publish it, with the YubiKey plugged in:

   ```sh
   pip install esptool python-pkcs11
   tools/sign_release.sh v0.7.0
   ```

   Type the PIV PIN, touch the key. The script checks the signature against
   `firmware/release_key.pem`, uploads the signed file and publishes the
   release. It also makes `tabchess_full.bin` (see below), checks that
   the signed app is intact in it, and uploads it too.
4. Edit the release's notes on GitHub: the Tab5 shows them before it
   installs.
5. Update the M5Burner listing: in M5Burner (signed in with the M5Stack
   account), USER CUSTOM, edit the TabChess entry, set the new version and
   upload `tabchess_full.bin` downloaded from the published release (not a
   local build: it is not signed and a Tab5 burned with it takes no
   updates). Check the SHA-256 against the release file, then burn it onto
   a Tab5 from the listing, without erasing the whole flash, and see that
   it boots.

## The single-file image (M5Burner, web flashers)

Each release has `tabchess_full.bin`: the bootloader, partition table,
OTA data and the signed app in one file, to be written at offset 0
(`esptool.py --chip esp32p4 write_flash 0x0 tabchess_full.bin`). It is
made by `tools/sign_release.sh` after signing, so it holds the signed app
and a Tab5 flashed with it takes later releases from the menu. It does not
write NVS or the storage partition, so Wi-Fi, the token and saved games stay
unless the flashing tool erases the whole flash first.

Use it for:

- **M5Burner**: upload it as the firmware file of the TabChess entry for
  each release, with the same version as `firmware/version.txt`.
- **A web flasher** (ESP Web Tools): point its manifest at the file, at
  offset 0.

## The rename to TabChess

The repository was renamed from `Lichess-Tab5` to `TabChess` after 0.7.0.
The 0.7.0 firmware asks `api.github.com/repos/vezzini/Lichess-Tab5/...`,
which GitHub answers with a 301 redirect, and its HTTP client does not
follow it: "Updates" shows an error (tested on a Tab5). So a Tab5 running
0.7.0 cannot see any later release. Flash the first release after the
rename over USB once (`tools/flash_release.sh`, or `tabchess_full.bin`); it
asks `vezzini/TabChess` directly and takes later releases from the menu.
The OTA asset stays `lichess_tab5.bin` and the app's project name stays
`lichess_tab5`: the Tab5 refuses a file with another project name.

## A fork

Set `TAB5_UPDATE_REPO` to the fork, make a key of your own as above, and
flash your first signed release over USB. Tab5s running this repository's
releases do not take a fork's updates, and the other way round.
