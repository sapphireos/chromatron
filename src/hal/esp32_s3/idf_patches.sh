#!/usr/bin/env bash
#
# Apply / revert the tracked ESP-IDF source patches kept in idf_patches/.
#
# The vendored IDF checkout at esp-idf/ is kept PRISTINE (vanilla v5.3.2,
# see the layout note in chromatron_build_s3.sh).  Where an upstream bug
# blocks us anyway, the fix lives here as a plain diff instead of a fork:
# chromatron_lib/build-esp32s3.sh runs "apply" before the build and
# "revert" when it exits, so the patched objects end up in the static
# libraries while the IDF tree goes back to vanilla right after.
#
#   usage: idf_patches.sh [apply | revert | status]     (default: status)
#
# Patches are `git diff` output applied with patch(1) -p1 against the IDF
# root.  apply and revert are both idempotent; apply fails loudly (nonzero
# exit) when a patch no longer applies cleanly, which means the IDF tree
# drifted from the pinned release - re-make the patch against v5.3.2 then.
#
# Current patches:
#   0001-spi_flash-auto-suspend-whitelist-0x46.patch
#       spi_flash_chip_generic_suspend_cmd_conf() rejects every vendor ID
#       except 0x20/0xa1, while spi_flash_chip_generic_get_caps() in the
#       very same file grants SPI_FLASH_CHIP_CAP_SUSPEND to 0x46 parts
#       ("XMC-D" - what this board ships, 0x464018).  Without the fix,
#       CONFIG_SPI_FLASH_AUTO_SUSPEND=y aborts the boot in
#       spi_flash_device_initialize().  Upstream inconsistency, one line.

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
IDF="${IDF_PATH:-$HERE/esp-idf}"
PATCH_DIR="$HERE/idf_patches"

is_applied()   { patch -p1 -s -N -r - -f -R --dry-run -d "$IDF" < "$1" >/dev/null 2>&1; }
can_apply()    { patch -p1 -s -N -r - -f     --dry-run -d "$IDF" < "$1" >/dev/null 2>&1; }

case "${1:-status}" in

apply)
    for p in "$PATCH_DIR"/*.patch; do
        [ -e "$p" ] || continue
        if is_applied "$p"; then
            echo "idf_patches: $(basename "$p"): already applied"
        elif can_apply "$p"; then
            patch -p1 -s -N -r - -f -d "$IDF" < "$p"
            echo "idf_patches: $(basename "$p"): applied to $IDF"
        else
            echo "idf_patches: $(basename "$p"): does NOT apply cleanly to $IDF" >&2
            exit 1
        fi
    done
    ;;

revert)
    # newest first, so overlapping patches undo in the opposite order
    patches=( "$PATCH_DIR"/*.patch )
    for (( i=${#patches[@]}-1; i>=0; i-- )); do
        p="${patches[i]}"
        [ -e "$p" ] || continue
        if is_applied "$p"; then
            patch -p1 -s -N -r - -f -R -d "$IDF" < "$p"
            echo "idf_patches: $(basename "$p"): reverted"
        else
            echo "idf_patches: $(basename "$p"): not applied"
        fi
    done
    ;;

status)
    for p in "$PATCH_DIR"/*.patch; do
        [ -e "$p" ] || continue
        if is_applied "$p"; then
            echo "idf_patches: $(basename "$p"): APPLIED in $IDF"
        elif can_apply "$p"; then
            echo "idf_patches: $(basename "$p"): not applied"
        else
            echo "idf_patches: $(basename "$p"): BROKEN (IDF tree drifted?)"
        fi
    done
    ;;

*)
    echo "usage: $0 [apply | revert | status]" >&2
    exit 2
    ;;

esac
