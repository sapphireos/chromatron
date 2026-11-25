#!/usr/bin/env bash

set -e

pushd src/hal/esp-idf
./install.sh
. ./export.sh
popd

# espcoredump.py info_corefile --core coredump --core-format raw src/chromatron/main.elf
espcoredump.py info_corefile --core coredump --core-format raw ../playground/hvac_9000/main.elf
# espcoredump.py info_corefile --core coredump --core-format raw ../playground/powermaster_9001/main.elf
# espcoredump.py info_corefile --core coredump --core-format raw ../playground/lasertrack/main.elf