#!/usr/bin/env bash
# from the IDF 5.3 idf_as_lib example, esp32s3 variant
set -euo pipefail
PARAM=""

TARGET=$(echo $0 | cut -s -f2 -d- | cut -s -f1 -d.)
if [[ -n $TARGET ]]
then
    PARAM="-DCMAKE_TOOLCHAIN_FILE=$IDF_PATH/tools/cmake/toolchain-${TARGET}.cmake -DTARGET=${TARGET} -GNinja"
fi

rm -rf build && mkdir build && cd build
cmake .. $PARAM
cmake --build .
