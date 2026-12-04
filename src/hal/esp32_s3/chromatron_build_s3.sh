#!/usr/bin/env bash
#
# Build driver for the IDF v5.3.2 static libraries used by hal_esp32_s3.
#
# Layout note: the ESP-IDF checkout at src/hal/esp32_s3/esp-idf is kept
# PRISTINE (vanilla v5.3.2 release source, zero modifications, same
# relationship src/hal/esp-idf has to the classic ESP32 port). All
# Chromatron-specific pieces live here in the HAL folder:
#
#   1. chromatron_lib/            - the idf_as_lib project that builds the
#                                    static libraries consumed by
#                                    targets/esp32_s3{,_boot}/settings.json
#   2. esp32s3_chromatron.ld      - generated linker script (step 5)
#   3. .idf-tools/                - IDF-managed toolchain/venv cache
#
# The lwip ARP-table bump (5.3 has no Kconfig for it; default is too small
# for our UDP peer count - PLAN.md, Key decisions) is injected as a compile
# definition from chromatron_lib/CMakeLists.txt, NOT by editing
# components/lwip/port/include/lwipopts.h.
#
# The ONE place where vanilla IDF genuinely cannot work unmodified (the
# 0x46 flash auto-suspend whitelist bug, see idf_patches/0001-*.patch) is
# handled the same way: the diff is tracked in idf_patches/, and
# chromatron_lib/build-esp32s3.sh applies it before the build and reverts
# it on exit - the IDF tree is patched only while building, never after.
#
# Run this script to (re)generate chromatron_lib/build/** and the linker
# script.

set -ex

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
IDF="$HERE/esp-idf"

IDF_VER=v5.3.2

# 1) if the tree is not present yet, vendor the pinned release into it
if [ ! -f "$IDF/components/lwip/port/include/lwipopts.h" ]; then
    TMP="$(mktemp -d)"
    curl -fL --retry 3 -o "$TMP/idf.zip" \
        "https://github.com/espressif/esp-idf/releases/download/$IDF_VER/esp-idf-$IDF_VER.zip"
    unzip -q "$TMP/idf.zip" -d "$TMP"
    cp -a "$TMP/esp-idf-$IDF_VER/." "$IDF/"
    rm -rf "$TMP"
fi

# 2) keep the IDF tree pristine: revert any idf_patches/ leftover (e.g. a
#    build killed before its revert trap ran) and undo any leftover ARP
#    overlay from the pre-move recipe (which sed-edited lwipopts.h in place).
"$HERE/idf_patches.sh" revert || true
if [ -d "$IDF/.git" ] || git -C "$IDF" rev-parse --git-dir >/dev/null 2>&1; then
    git -C "$IDF" checkout -- components/lwip/port/include/lwipopts.h 2>/dev/null || true
fi

# 3) toolchains + env (kept out of the repo by default)
export IDF_PATH="$IDF"
export IDF_TOOLS_PATH="${IDF_TOOLS_PATH:-$HERE/.idf-tools}"
"$IDF/install.sh" esp32s3
. "$IDF/export.sh"

# 4) idf_as_lib build (in place)
pushd "$HERE/chromatron_lib"
rm -rf build
./build-esp32s3.sh
popd

# 5) regenerate esp32s3_chromatron.ld from the build's memory.ld + sections.ld,
#    then apply the SapphireOS section placements (fwinfo/kv_meta/service first
#    in .flash.text so the segment load address equals FW_INFO_ADDR; gfx
#    routing sections in .flash.rodata). Mirrors targets/esp32/esp32.project.ld.
LD="$HERE/esp32s3_chromatron.ld"
BUILD_LD="$HERE/chromatron_lib/build/esp-idf/esp_system/ld"
{
    echo "/* esp32s3_chromatron.ld - generated (memory.ld + sections.ld from"
    echo "   chromatron_lib/build) with SapphireOS section placement patches."
    echo "   Regenerate via chromatron_build_s3.sh; see also targets/esp32_s3/esp32s3.project.ld */"
    cat "$BUILD_LD/memory.ld" "$BUILD_LD/sections.ld"
} > "$LD"

python3 - "$LD" <<'PYEOF'
import sys
path = sys.argv[1]
s = open(path).read()

fwinfo_block = '''  .flash.text :
  {
    _stext = .;

    /* Sapphire firmware info section - MUST be first in .flash.text so that
       the segment load address equals FW_INFO_ADDR (0x42000020), matching
       targets/esp32_s3/settings.json and the build tool segment scan. */
    *(.fwinfo)
    KEEP(*(.fwinfo))

    /* Key-value service meta data sections */
    *(.kv_meta_start)
    KEEP(*(.kv_meta_start))
    *(.kv_meta)
    KEEP(*(.kv_meta))
    *(.kv_meta_end)
    KEEP(*(.kv_meta_end))

    *(.kv_opt_start)
    KEEP(*(.kv_opt_start))
    *(.kv_opt)
    KEEP(*(.kv_opt))
    *(.kv_opt_end)
    KEEP(*(.kv_opt_end))

    /* Presence service meta data sections */
    *(.service_start)
    KEEP(*(.service_start))
    *(.service)
    KEEP(*(.service))
    *(.service_end)
    KEEP(*(.service_end))

    /* end SapphireOS */
'''
old = '  .flash.text :\n  {\n    _stext = .;\n'
assert s.count(old) == 1, 'flash.text anchor not unique'
s = s.replace(old, fwinfo_block)

routing = '''    soc_reserved_memory_region_end = ABSOLUTE(.);

    /* Routing table entry sections (SapphireOS gfx) */
    *(.routing_start)
    KEEP(*(.routing_start))
    *(.routing)
    KEEP(*(.routing))
    *(.routing_end)
    KEEP(*(.routing_end))
'''
old = '    soc_reserved_memory_region_end = ABSOLUTE(.);\n'
assert s.count(old) == 1, 'rodata anchor not unique'
s = s.replace(old, routing)

# BOOTDATA loader/app handoff: reserve the last 16 bytes of app-usable DRAM
# (top of dram0_0_seg). The identical region is defined in
# targets/esp32_s3/esp32s3.project.ld and targets/esp32_s3_boot/esp32s3.bootloader.ld
# (0x3FCDB6F0). Mirrors the classic ESP32 dram0_boot_seg arrangement.
old = '  dram0_0_seg (RW) : org = (0x3FC88000), len = ((0x403CB700 - (0x40378000 - 0x3FC88000)) - 0x3FC88000)\n'
new = '  dram0_0_seg (RW) : org = (0x3FC88000), len = ((0x403CB700 - (0x40378000 - 0x3FC88000)) - 0x3FC88000 - 16) /* -16: .bootdata */\n'
assert s.count(old) == 1, 'dram0_0_seg anchor not unique'
s = s.replace(old, new)

open(path, 'w').write(s)
print('esp32s3_chromatron.ld patched with SapphireOS sections')
PYEOF

echo "=== chromatron_build_s3 DONE ==="
echo "artifacts: $HERE/chromatron_lib/build/esp-idf/**/*.a"
