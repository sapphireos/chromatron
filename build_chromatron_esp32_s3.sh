#!/usr/bin/env bash

# ESP32-S3 (CrowPanel Advance 5 HMI) build.
#
# NOTE: uses the in-repo build tool rather than the installed sapphiremake,
# because the ESP32S3 toolchain/mode support currently only lives in
# python/chromatron/sapphire/buildtools/core.py (the installed copy predates it).
# Once the installed package is updated, these lines can switch back to
# plain `sapphiremake ...`.

set -e
cd "$(dirname "$0")"

SAPPHIREMAKE="python3 -m sapphire.buildtools.core"
export PYTHONPATH=python/chromatron

# bring-up app: sapphire OS + hal_esp32_s3 + chromatron_no_led
# (hal_esp32_s3 is also pulled in via LIBRARIES in targets/esp32_s3/settings.json;
# listing it explicitly makes this script self-contained)
$SAPPHIREMAKE -p sapphire -p hal_esp32_s3 -p chromatron_no_led -c
$SAPPHIREMAKE -p sapphire -p hal_esp32_s3 -p chromatron_no_led -t esp32_s3

# full app (pixel/display driver workstream - not yet ported for esp32_s3):
# $SAPPHIREMAKE -p sapphire -p hal_esp32_s3 -p lib_battery -p lib_gfx -p lib_chromatron -p chromatron -c
# $SAPPHIREMAKE -p sapphire -p hal_esp32_s3 -p lib_battery -p lib_gfx -p lib_chromatron -p chromatron -t esp32_s3

# loader (second stage bootloader): ./build_chromatron_esp32_s3_loader.sh
