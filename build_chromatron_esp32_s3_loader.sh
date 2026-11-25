#!/usr/bin/env bash

# ESP32-S3 (CrowPanel Advance 5 HMI) second stage bootloader build.
#
# Produces src/bootloaders/loader_esp32_s3/main.bin (+ main.hex): the IDF 5.3.2
# second stage (bootloader_init -> partition select -> app load) wrapped by the
# Sapphire loader protocol (src/bootloaders/loader_esp32_s3), flashed at 0x0.
# Factory-load with: PYTHONPATH=python/chromatron python3 -m sapphire.buildtools.core --load_esp32s3_loader -p /dev/ttyACM0
#
# NOTE: uses the in-repo build tool rather than the installed sapphiremake,
# because the ESP32S3 toolchain/mode support currently only lives in
# python/chromatron/sapphire/buildtools/core.py (the installed copy predates it).
# Once the installed package is updated, these lines can switch back to
# plain `sapphiremake ...`.
#
# sapphire + hal_esp32_s3 are compiled for the esp32_s3_loader board first:
# the loader links their objects directly (see ESP32LoaderBuilder in core.py).

set -e
cd "$(dirname "$0")"

SAPPHIREMAKE="python3 -m sapphire.buildtools.core"
export PYTHONPATH=python/chromatron

$SAPPHIREMAKE -p sapphire -p hal_esp32_s3 -p loader_esp32_s3 -c
$SAPPHIREMAKE -p sapphire -p hal_esp32_s3 -p loader_esp32_s3 -t esp32_s3_loader --loader
