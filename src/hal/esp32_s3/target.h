/*
// <license>
// 
//     This file is part of the Sapphire Operating System.
// 
//     Copyright (C) 2013-2026  Jeremy Billheimer
// 
// 
//     This program is free software: you can redistribute it and/or modify
//     it under the terms of the GNU General Public License as published by
//     the Free Software Foundation, either version 3 of the License, or
//     (at your option) any later version.
// 
//     This program is distributed in the hope that it will be useful,
//     but WITHOUT ANY WARRANTY; without even the implied warranty of
//     MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//     GNU General Public License for more details.
// 
//     You should have received a copy of the GNU General Public License
//     along with this program.  If not, see <http://www.gnu.org/licenses/>.
// 
// </license>
 */

#ifndef _TARGET_H
#define _TARGET_H

#ifndef BOOTLOADER_BUILD
#include "esp_task.h"
#endif

// CrowPanel Advance 5" HMI (ESP32-S3-WROOM-1-N16R8)
// See src/hal/esp32_s3/PLAN.md for scope: display, I2C, SPI, UART.

// modules
// #define ENABLE_TIME_SYNC
#define ENABLE_WIFI
#define ENABLE_NETWORK
// command UART: UDP-over-serial on the ROM/debug UART0 (shared with trace),
// same arrangement as the classic ESP32 target.
#define ENABLE_USB_UDP_TRANSPORT
#define ENABLE_FFS
#define ENABLE_GFX
// CrowPanel ST7262 panel + STC8H backlight (hal_display.c)
#define ENABLE_DISPLAY
// CrowPanel GT911 capacitive touch (hal_touch.c)
#define ENABLE_TOUCH
// LVGL 9.3 UI stack (lv_port.c): renders into the display framebuffer,
// GT911 as pointer input, lv_timer_handler on a 20 ms OS thread
#define ENABLE_LVGL
// #define ENABLE_POWER
// #define ENABLE_LINK4
// NTP clock: sapphireos ntp/sntp stack (pool.ntp.org default, auto-starts
// once the IP is up); feeds the LVGL status bar clock (lv_port.c)
#define ENABLE_TIME_NTP
// #define ENABLE_LEGACY_VM
// battery reporting lives on the STC8H co-MCU ADCs, not ESP GPIOs
// #define ENABLE_BATTERY
// #define ENABLE_AUX_BATTERY
// #define ENABLE_SOLAR
// #define ENABLE_LED_DETECT
// #define ENABLE_EVENT_LOG

// DEBUG!
// Turn this off for normal operation!
#define ENABLE_TRACE // bring-up: uncomment for production build


// wifi
#define WIFI_MAX_PORTS          64
#define WIFI_MAX_IGMP           8

// pixel config
// no pixel driver in this milestone: no hal_pixel.c, no pixel connector on
// the board (see PLAN.md); pixel modules stay off
// #define FADER_RATE              20
// #define MAX_PIXELS              1024
// #define N_PIXEL_OUTPUTS         1
// #define PIXEL_SPI_CHANNEL		0
#define USER_SPI_CHANNEL        0

// display config (CrowPanel 5": ST7262 800x480 RGB565, PSRAM framebuffer)
#define DISPLAY_WIDTH           800
#define DISPLAY_HEIGHT          480

// VM config
#define VM_ENABLE_GFX
// #define VM_ENABLE_KV
// #define VM_ENABLE_CATBUS
#define VM_MAX_IMAGE_SIZE   	8192
#define VM_MAX_CYCLES       	64000
#define VM_MIN_DELAY                10
#define VM_MAX_VMS                  4
#define VM_MAX_CALL_DEPTH           8
#define VM_MAX_THREADS              8

// KV
#define KV_CACHE_SIZE 16

// list
// #define ENABLE_LIST_ATOMIC

// memory
#define MAX_MEM_HANDLES         512
#define MEM_MAX_STACK           (1024 * 6)
#define MEM_HEAP_SIZE			65535

// flash fs
// maximum number of blocks the FS can handle
// NOTE: 16 MB flash on this board; partition plan is a bring-up decision
// (see PLAN.md) - these mirror the esp32 values for now
#define FFS_BLOCK_MAX_BLOCKS 1024

#define FLASH_FS_MAX_USER_FILES 64

#define FLASH_FS_TIMING
#define FLASH_FS_CACHE
#define FFS_CACHE_ENTRIES 128

#define FFS_ALIGN32

// virtual fs
#define FS_MAX_VIRTUAL_FILES 32

// Firmware slot 0 (flash_fs_partitions.h: starts at 0x1000; the slot
// contains the factory app at 0x10000; the loader image itself lives at 0x0,
// below the slot).
// 4 MB (FW_MAX_SIZE 4092 K, BOOTLOADER_INFO_BLOCK 0x400000): room to grow
// past the LVGL 9.3 app (~1 MB).  History: 1 MB put the app tail over
// BOOTLOADER_INFO_BLOCK (was 0x10F000) and EEPROM (was 0x110000); 2 MB fit
// the first LVGL image.  MUST stay >= app image size + 4K info block, and
// the factory partition in src/bootloaders/loader_esp32_s3/partitions.csv
// must cover [0x10000, BOOTLOADER_INFO_BLOCK) = 0x3F0000.  NOTE: changing
// this moves the EEPROM (KV) and file-system regions - persisted KV (wifi
// creds) is lost on move.
#define FLASH_FS_FIRMWARE_0_SIZE_KB     4096
#define FLASH_FS_FIRMWARE_1_SIZE_KB     0
#define FLASH_FS_FIRMWARE_2_SIZE_KB     0
#define FLASH_FS_EEPROM_SIZE_KB     	128

// logging
#define LOG_MAX_BUFFER_SIZE     2048
#define ENABLE_LOG_TO_TRACE_PRINT

// ARP
#define ARP_GRATUITOUS_INTERVAL 16

// leave one block at end for bootloader information
#define FW_MAX_SIZE ( FLASH_FS_FIRMWARE_0_SIZE_KB * 1024  - FLASH_FS_ERASE_BLOCK_SIZE )

#define BOOTLOADER_INFO_BLOCK ( FLASH_FS_FIRMWARE_0_PARTITION_START + FW_MAX_SIZE )

// ESP32-S3: the app image is still flashed at 0x10000 (classic ESP32
// convention kept - the S3 ROM boots the second stage from 0x0, partition
// table at 0x8000, app at 0x10000).
#define FW_SPI_START_OFFSET 0x00010000

// ESP32-S3 flash MMU: .flash.text is based at 0x42000020 (the +0x20 covers
// the 0x18-byte image header + 0x08-byte segment header, so flash cache
// satisfies paddr % 64K == vaddr % 64K). .fwinfo is placed first in
// .flash.text (esp32s3_chromatron.ld), so it lives exactly at this address.
#define FLASH_START         0x42000000
#define FW_INFO_ADDRESS     0x00000020
#define FW_LENGTH_ADDRESS   FW_INFO_ADDRESS
#define FW_LOAD_ADDR        ( FLASH_START + FW_INFO_ADDRESS )

// asserts
// comment this out to turn off compiler asserts
#define INCLUDE_COMPILER_ASSERTS

// comment this out to turn off run-time asserts
#define INCLUDE_ASSERTS

// #define DISABLE_FFS_FW_COPY

// recovery mode
// #define DISABLE_SAFE_MODE

// #define DISABLE_RECOVERY_MODE

// #define HALT_ON_ASSERT

#endif
