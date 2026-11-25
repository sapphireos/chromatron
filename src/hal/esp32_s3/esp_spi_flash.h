/*
//
//     This file is part of the Sapphire Operating System.
//
//     ESP32-S3 IDF 5 compatibility shim.
//
//     IDF 5 removed the legacy spi_flash_read()/write()/erase_sector()
//     compatibility API that IDF 4.x provided in esp_spi_flash.h. The shared
//     Sapphire OS sources (config.c, keyvalue.c, ffs_fw.c) still use it, so
//     this header (which shadows IDF's stub esp_spi_flash.h, because the HAL
//     include path is searched first) maps them onto the esp_flash_t API.
//     Passing a NULL chip selects esp_flash_default_chip in IDF 5.
//     spi_flash_mmap()/munmap() still exist in IDF 5 and are passed through.
//
*/

#ifndef _ESP_SPI_FLASH_COMPAT_H
#define _ESP_SPI_FLASH_COMPAT_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include "esp_err.h"
#include "esp_flash.h"
#include "spi_flash_mmap.h"

static inline esp_err_t spi_flash_read( uint32_t addr, void *dst, size_t size ){

    // NULL chip selects esp_flash_default_chip
    return esp_flash_read( NULL, dst, addr, size );
}

static inline esp_err_t spi_flash_write( uint32_t addr, const void *src, size_t size ){

    return esp_flash_write( NULL, src, addr, size );
}

static inline esp_err_t spi_flash_erase_sector( uint32_t off_sector ){

    return esp_flash_erase_region( NULL, ((uint32_t)off_sector) * SPI_FLASH_SEC_SIZE, SPI_FLASH_SEC_SIZE );
}

static inline esp_err_t spi_flash_erase_range( uint32_t start_addr, uint32_t size ){

    return esp_flash_erase_region( NULL, start_addr, size );
}

#endif
