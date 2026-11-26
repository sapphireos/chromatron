cmake_minimum_required(VERSION 3.16)

project(idf_as_lib C)

# S3 sibling of src/hal/esp-idf/chromatron_lib (IDF 4.4, classic ESP32).
# Built against vanilla ESP-IDF v5.3.2; see chromatron_build_s3.sh.

if("${TARGET}" STREQUAL "esp32s3")
    # Include for ESP-IDF build system functions
    include($ENV{IDF_PATH}/tools/cmake/idf.cmake)
    # ARP table bump (lwip's opt.h default is 2, too small for our UDP peer
    # count; IDF 5.3 has no Kconfig for it). Injected as a compile definition
    # so the vendored IDF tree stays pristine; lwip/opt.h honors it via its
    # #ifndef guard, exactly like a lwipopts.h line would.
    idf_build_set_property(COMPILE_OPTIONS "-DARP_TABLE_SIZE=64" APPEND)
    # Create idf::<target> and idf::freertos static libraries; additional
    # components are pulled in as needed based on the dependency tree
    # idf_build_process() (unlike project()) does not auto-read
    # sdkconfig.defaults, and SDKCONFIG_DEFAULTS passed via
    # idf_build_set_property beforehand is reset by its own defaulting
    # (__build_set_default) - it has to be an argument here.  With it, the
    # checked-in sdkconfig is fully regenerable (delete it and rebuild).
    idf_build_process(esp32s3
                    SDKCONFIG_DEFAULTS ${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults
                    COMPONENTS
                        freertos
                        esptool_py
                        esp_wifi
                        esp_netif
                        esp_event
                        esp_timer
                        esp_pm
                        esp_lcd
                        driver
                        vfs
                        console
                        nvs_flash
                        spi_flash
                        partition_table
                        bootloader_support
                        sdmmc
                        fatfs
                    SDKCONFIG ${CMAKE_CURRENT_LIST_DIR}/sdkconfig
                    BUILD_DIR ${CMAKE_BINARY_DIR})
else()
    message(FATAL_ERROR "hal_esp32_s3 idf_as_lib builds TARGET=esp32s3 only")
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(elf_file ${CMAKE_PROJECT_NAME}.elf)
add_executable(${elf_file} main.c)

target_link_libraries(${elf_file} idf::freertos idf::spi_flash)
# idf_build_process() does not propagate the esp_phy prebuilt link directory
# to this anchor ELF (normal project builds do): point at it explicitly, the
# same way targets/esp32/settings.json does for the classic ESP32 port.
target_link_directories(${elf_file} PRIVATE
    $ENV{IDF_PATH}/components/esp_phy/lib/esp32s3)
# Attach additional targets to the executable file for flashing,
# linker script generation, partition_table generation, etc.
idf_build_executable(${elf_file})
