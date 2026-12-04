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

// pure app startup: excluded from the second stage bootloader build
#ifndef BOOTLOADER_BUILD
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "esp_log.h"
#include "esp_spi_flash.h"
#include "nvs_flash.h"

#include "sapphire.h"
#include "init.h"
#include "threading.h"

#ifdef ENABLE_DISPLAY
#include "hal_display.h"
#endif

#ifdef ENABLE_TOUCH
#include "hal_touch.h"
#endif

#ifdef ENABLE_LVGL
#include "lv_port.h"
#endif


void app_v_init( void ) __attribute__((weak));
void libs_v_init( void ) __attribute__((weak));

void sapphire_main();

#ifdef CONFIG_FREERTOS_UNICORE
#define SAPPHIRE_TASK_PRIO ESP_TASK_PRIO_MIN
#else
#define SAPPHIRE_TASK_PRIO ESP_TASK_MAIN_PRIO
#endif

void app_main()
{
    #ifdef CONFIG_FREERTOS_UNICORE
        int core = 0;
        #pragma message "ESP32 Single Core"
    #else
        int core = 1;
        #pragma message "ESP32 Dual Core"
    #endif

    #ifdef CONFIG_FREERTOS_OPTIMIZED_SCHEDULER
        #pragma message "FreeRTOS optimized scheduler enabled"
    #endif

    xTaskCreatePinnedToCore(&sapphire_main, "sapphire",
                            MEM_MAX_STACK, NULL,
                            SAPPHIRE_TASK_PRIO, NULL, core);    
}

void sapphire_main()
{
    trace_printf("\r\nESP32 SDK version:%s\r\n", esp_get_idf_version());

    //Initialize NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
      ESP_ERROR_CHECK(nvs_flash_erase());
      ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
    
    // set run time logging
    #ifdef ENABLE_TRACE
    // esp_log_level_set("*", ESP_LOG_INFO);
    // esp_log_level_set("*", ESP_LOG_DEBUG);
    esp_log_level_set("*", ESP_LOG_VERBOSE); // most output
    #endif

    esp_log_level_set("gpio", ESP_LOG_NONE);

    // sapphireos init
    if( sapphire_i8_init() == 0 ){
            
        if( app_v_init != 0 ){            

            app_v_init();
        }

        if( libs_v_init != 0 ){

            libs_v_init();
        }
    }

    #ifdef ENABLE_DISPLAY
    // panel + backlight come up on a normal boot regardless of app mode
    // (bring-up aid).  NOT in SapphireOS safe mode (unexpected reset /
    // recovery counter): the OS runs reduced there (KV optional entries
    // dropped, signals disabled, a commanded shutdown reboots immediately)
    // so the panel stack is pure waste and crash surface (internal-RAM
    // bounce buffers, LVGL draw buffers, extra tasks, I2C traffic).  A
    // prior build proved the downside the hard way: display ENOMEM in a
    // crash-loop boot went on to NULL-deref in the LVGL flush and
    // bootlooped the device.
    if( sys_u8_get_mode() != SYS_MODE_SAFE ){

        hal_display_v_init();
    }
    else{

        trace_printf("safe mode: display/touch/LVGL skipped\r\n");
    }
    #endif

    #ifdef ENABLE_TOUCH
    // after display: same I2C bus, resync sweep already done there;
    // likewise skipped in safe mode (see display note)
    if( sys_u8_get_mode() != SYS_MODE_SAFE ){

        hal_touch_v_init();
    }
    #endif

    #ifdef ENABLE_LVGL
    // after display + touch: drives both (framebuffer flush, pointer indev)
    // skipped when the panel failed to come up OR was intentionally left
    // down (safe mode): the LVGL thread would only burn cycles flushing
    // into NULL
    if( hal_display_b_ready() ){

        hal_lvgl_v_init();
    }
    #endif
    
    sapphire_run();

    while(1){

        thread_core();

        // NOTE: do NOT write vTaskDelay(1 / portTICK_PERIOD_MS): with
        // CONFIG_FREERTOS_HZ=100 that integer-divides to 0, the task never
        // blocks, IDLE1 never runs, and the TWDT fires on IDLE1 every
        // timeout. One tick (10 ms at 100 Hz) is coarser than the classic
        // 1 ms but finer than the thread alarm granularity anyway.
        vTaskDelay( 1 );

        // trace_printf( "%u\r\n", thread_u32_get_next_alarm_delta() );

        // esp_sleep_enable_timer_wakeup( 10000 );
        // esp_light_sleep_start();    
    }

    #if 0
    /* Print chip information */
    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);
    printf("This is ESP32 chip with %d CPU cores, WiFi%s%s, ",
            chip_info.cores,
            (chip_info.features & CHIP_FEATURE_BT) ? "/BT" : "",
            (chip_info.features & CHIP_FEATURE_BLE) ? "/BLE" : "");

    printf("silicon revision %d, ", chip_info.revision);

    printf("%dMB %s flash\n", spi_flash_get_chip_size() / (1024 * 1024),
            (chip_info.features & CHIP_FEATURE_EMB_FLASH) ? "embedded" : "external");

    for (int i = 10; i >= 0; i--) {
        printf("Restarting in %d seconds...\n", i);
        vTaskDelay(1000 / portTICK_PERIOD_MS);
    }
    printf("Restarting now.\n");
    fflush(stdout);
    esp_restart();
    #endif
}
#endif // BOOTLOADER_BUILD
