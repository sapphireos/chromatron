#!/usr/bin/env bash
# from the IDF 5.3 idf_as_lib example, esp32s3 variant
#
# NOTE: this wrapper applies the tracked IDF source fixes from
# ../idf_patches/ for the duration of the build and reverts them on exit
# (idf_patches.sh), keeping the vendored esp-idf tree pristine.  Building
# this project any other way (raw idf.py) silently produces UNPATCHED
# libraries - with CONFIG_SPI_FLASH_AUTO_SUSPEND=y that means a boot abort,
# so always build through this script.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

"$HERE/../idf_patches.sh" apply
cleanup() { "$HERE/../idf_patches.sh" revert || true; }
trap cleanup EXIT

PARAM=""

TARGET=$(echo $0 | cut -s -f2 -d- | cut -s -f1 -d.)
if [[ -n $TARGET ]]
then
    PARAM="-DCMAKE_TOOLCHAIN_FILE=$IDF_PATH/tools/cmake/toolchain-${TARGET}.cmake -DTARGET=${TARGET} -GNinja"
fi

rm -rf build && mkdir build && cd build
cmake .. $PARAM
cmake --build .
