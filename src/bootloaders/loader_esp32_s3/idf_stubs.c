// <license>
//
//     This file is part of the Sapphire Operating System.
//
//     Copyright (C) 2013-2022  Jeremy Billheimer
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

// Stub definitions for IDF libraries built with the app configuration.
//
// The bootloader links the app-built idf_as_lib static libraries, so archive
// members are pulled in (and their references must resolve) even when the
// code paths that call them never run before the app is loaded.

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "esp_err.h"
#include "esp_ipc.h"
#include "esp_log.h"
#include "esp_flash.h"
#include "spi_flash_mmap.h"
#include "esp_partition.h"
#include "bootloader_flash_priv.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

// The panic handler (reachable through esp_system) references these app-only
// services. On a panic in the bootloader we simply want the reset to happen,
// so they do nothing and report failure.

esp_err_t esp_core_dump_to_flash( const void * regs, size_t len ){

    return ESP_FAIL;
}

void esp_ota_get_app_elf_sha256( uint8_t * buffer, size_t len ){

}

// The stage two bootloader image must fit below the partition table at
// 0x8000 (28KB budget). The app-built idf_as_lib libraries drag in the app
// logging stack (log.c pulls in freertos locks and newlib stdio) and the
// esp_err name table; that is roughly 25KB of code and data that IDF's own
// bootloader avoids by compiling those components with BOOTLOADER_BUILD.
// These stubs reproduce the bootloader configuration: ESP_LOGx routes to the
// ROM printf (same as ESP_EARLY_LOGx), errors have no names, and the kernel
// glue resolves to no-ops. They are deliberately strong definitions: if a
// future change pulls the real log.c / esp_err_to_name.c back in, the link
// fails with a duplicate definition instead of silently overflowing the
// bootloader partition again.

// bootloader_flash.c references this log.c global, which is what drags log.c
// (and its freertos lock dependency) in. Defining it here keeps log.c out.
__attribute__((weak)) esp_log_level_t esp_log_default_level = ESP_LOG_INFO;

esp_log_level_t esp_log_level_get( const char * tag ){

    return ESP_LOG_DEBUG;
}

void esp_log_level_set( const char * tag, esp_log_level_t level ){

}

uint32_t esp_log_timestamp( void ){

    return 0;
}

uint32_t esp_log_early_timestamp( void ){

    return 0;
}

void esp_log_writev( esp_log_level_t level, const char * tag, const char * format, va_list args ){

    static char s_log_buf[ 256 ];

    // nano vsnprintf + rom uart printf: what ESP_EARLY_LOGx does, without
    // pulling log.c (and with it the freertos locks and full stdio) in
    if( vsnprintf( s_log_buf, sizeof(s_log_buf), format, args ) > 0 ){

        esp_rom_printf( "%s", s_log_buf );
    }
}

void esp_log_write( esp_log_level_t level, const char * tag, const char * format, ... ){

    va_list args;
    va_start( args, format );
    esp_log_writev( level, tag, format, args );
    va_end( args );
}

const char * esp_err_to_name( esp_err_t code ){

    return "ESP_ERR";
}

// pre-scheduler kernel glue. the bootloader never starts the scheduler, so
// these resolve the freertos references from the app-built libraries (log
// locks, spinlocks, spi ops) without linking tasks.c/queue.c/port.c.
// marked weak so a genuine definition always wins if its archive member is
// pulled in by some other reference.

__attribute__((weak)) BaseType_t xPortInIsrContext( void ){

    return 0;
}

__attribute__((weak)) BaseType_t xPortInterruptedFromISRContext( void ){

    return 0;
}

__attribute__((weak)) uint32_t xPortGetTickRateHz( void ){

    return configTICK_RATE_HZ;
}

__attribute__((weak)) void vPortYieldOtherCore( BaseType_t coreid ){

}

__attribute__((weak)) void vPortAssertIfInISR( void ){

}

__attribute__((weak)) void vPortExitCritical( portMUX_TYPE * mux ){

}

__attribute__((weak)) BaseType_t xPortEnterCriticalTimeout( portMUX_TYPE * mux, BaseType_t timeout ){

    return pdTRUE;
}

__attribute__((weak)) BaseType_t xPortEnterCriticalTimeoutCompliance( portMUX_TYPE * mux, BaseType_t timeout ){

    return pdTRUE;
}

__attribute__((weak)) void vTaskSuspendAll( void ){

}

__attribute__((weak)) BaseType_t xTaskResumeAll( void ){

    return pdFALSE;
}

__attribute__((weak)) TickType_t xTaskGetTickCount( void ){

    return 0;
}

__attribute__((weak)) TickType_t xTaskGetTickCountFromISR( void ){

    return 0;
}

__attribute__((weak)) BaseType_t xTaskGetSchedulerState( void ){

    return taskSCHEDULER_NOT_STARTED;
}

__attribute__((weak)) TaskHandle_t xTaskGetCurrentTaskHandle( void ){

    return NULL;
}

__attribute__((weak)) UBaseType_t uxTaskPriorityGet( const TaskHandle_t task ){

    return 0;
}

__attribute__((weak)) void vTaskPrioritySet( TaskHandle_t task, UBaseType_t priority ){

}

__attribute__((weak)) QueueHandle_t xQueueCreateMutex( const uint8_t type ){

    return ( QueueHandle_t ) 1; // never taken for real: see the stub locks below
}

__attribute__((weak)) BaseType_t xQueueSemaphoreTake( QueueHandle_t queue, TickType_t ticks ){

    return pdTRUE;
}

__attribute__((weak)) BaseType_t xQueueGenericSend( QueueHandle_t queue, const void * const item, TickType_t ticks, const BaseType_t copy_position ){

    return pdTRUE;
}

__attribute__((weak)) BaseType_t xQueueGiveMutexRecursive( QueueHandle_t mutex ){

    return pdTRUE;
}

__attribute__((weak)) BaseType_t xQueueTakeMutexRecursive( QueueHandle_t mutex, TickType_t ticks ){

    return pdTRUE;
}

// startup.c (app startup, defines call_start_cpu0) is pulled in only through
// system_time.c's g_startup_time reference. Defining the variable here keeps
// startup.c / cpu_start.c out of the link: the bootloader provides its own
// call_start_cpu0 entry in main.c.
__attribute__((weak)) uint64_t g_startup_time = 0;

// the spi_flash component dispatches flash ops onto CPU 0 via esp_ipc_call,
// which refuses calls before the scheduler is running. at bootloader time the
// second core is not started yet, so running the op inline is exactly what the
// pre-scheduler fast path in esp_ipc would do (and what the idf 3.x
// mutex-only os layer did). defining this here keeps esp_ipc.c out of the
// link, so the loader's erase/write/read ops run inline.
esp_err_t esp_ipc_call( uint32_t cpu_id, esp_ipc_func_t func, void * arg ){

    func( arg );

    return ESP_OK;
}

esp_err_t esp_ipc_call_blocking( uint32_t cpu_id, esp_ipc_func_t func, void * arg ){

    func( arg );

    return ESP_OK;
}

// The idf static libraries this image links are built with the app
// configuration, so the spi_flash component routes reads through the cache
// mmap layer (heap allocator, ipc dispatch) and its locks need the scheduler.
// None of that works before the scheduler is running, and all of it together
// is about 8KB of the 28KB image budget. These forwarders send the flash
// accesses that the shared sapphire modules (keyvalue / config / ffs_fw) make
// straight to the bootloader flash driver, which is the same operation done
// with rom level access and no allocator. Deliberately strong definitions: if
// the real spi_flash implementation is ever linked back in, the duplicate
// definition fails the link instead of silently overflowing the partition.

esp_err_t esp_flash_read( esp_flash_t * chip, void * buffer, uint32_t address, uint32_t length ){

    return bootloader_flash_read( address, buffer, length, false );
}

esp_err_t esp_flash_write( esp_flash_t * chip, const void * buffer, uint32_t address, uint32_t length ){

    return bootloader_flash_write( address, ( void * ) buffer, length, false );
}

esp_err_t esp_flash_erase_region( esp_flash_t * chip, uint32_t start, uint32_t size ){

    return bootloader_flash_erase_region( start, size );
}

esp_err_t esp_flash_erase_sector( esp_flash_t * chip, uint32_t sector ){

    return bootloader_flash_erase_sector( sector );
}

// hal_wifi references the coredump partition (app only code, never reached in
// the bootloader). Keeping esp_partition.c out of the link also keeps the
// esp_flash api and the mmap layer out with it.
const esp_partition_t * esp_partition_find_first( esp_partition_type_t type, esp_partition_subtype_t subtype, const char * label ){

    return NULL;
}

esp_err_t esp_partition_read( const esp_partition_t * partition, size_t src_addr, void * dst_addr, size_t size ){

    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t esp_partition_erase_range( const esp_partition_t * partition, size_t offset, size_t size ){

    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t spi_flash_mmap( size_t src_addr, size_t size, spi_flash_mmap_memory_t memory, const void ** out_ptr, spi_flash_mmap_handle_t * out_handle ){

    return ESP_ERR_NOT_SUPPORTED;
}

uint32_t spi_flash_mmap_get_free_pages( spi_flash_mmap_memory_t memory ){

    return 0;
}

void spi_flash_munmap( spi_flash_mmap_handle_t handle ){

}
