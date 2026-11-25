#!/usr/bin/env bash

# lib_veml7700 is linked into the loader (transitive dependency of hal_esp32),
# so it must be compiled for esp32 here too - otherwise the link picks up
# stale objects from whatever target was built last

sapphiremake -p sapphire -p hal_esp32 -p lib_battery -p lib_gfx -p lib_chromatron -p lib_veml7700 -p loader_esp32 -c
sapphiremake -p sapphire -p hal_esp32 -p lib_battery -p lib_gfx -p lib_chromatron -p lib_veml7700 -p loader_esp32 -t esp32_loader --loader
