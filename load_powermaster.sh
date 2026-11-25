#!/usr/bin/env bash

pushd ../playground/powermaster_9001
./load_esp32.sh
popd

python3 serial_monitor.py /dev/ttyUSB0 115200