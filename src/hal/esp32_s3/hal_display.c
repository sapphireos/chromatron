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

// ST7262 800x480 RGB565 parallel panel (CrowPanel Advance 5") via esp_lcd
// RGB + PSRAM framebuffer; backlight through the STC8H1K28 co-MCU @0x30.
// Panel timings and pin map from the vendor factory reference
// (CrowPanel example/V1.2_and_V1.3/IDF_Code/Lesson04:
//  waveshare_rgb_lcd_port.c + main.c).  GT911 touch is a later milestone.

#include "system.h"
#include "config.h"
#include "logging.h"
#include "i2c.h"

#include "hal_display.h"
#include "hal_boards.h"
#include "hal_i2c.h"

// not linked into the loader build, but the HAL library still compiles
// for the boot board (fewer IDF include dirs): stay empty under BOOTLOADER
#if defined(ENABLE_DISPLAY) && !defined(BOOTLOADER)

#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_lcd_panel_ops.h"

static const char *TAG = "display";

#define STC8H_BACKLIGHT_ADDR        0x30

// vendor reference: 16 MHz pixel clock, active-neg PCLK, 4/8/8 porches
#define DISPLAY_PIXCLK_HZ           ( 16 * 1000 * 1000 )

// DMA bounce buffer height in lines (internal DMA-capable RAM:
// DISPLAY_H_RES * N * 2 bytes, two buffers); refills are ISR-driven.
// 30 lines, not the IDF-minimum 10: the bounce scheme copies the whole
// PSRAM framebuffer at frame rate (~29 MB/s at 16 MHz pclk - most of
// practical octal-PSRAM read bandwidth, with XIP code fetch and LVGL on
// top), so the panel lives near the PSRAM bandwidth ceiling.  Flash ops
// are now bus-suspended (auto suspend + XIP-from-PSRAM) but their command
// issues / status polls still hold MSPI for short windows; a 10-line
// buffer only tolerates ~0.5 ms of PSRAM stall per refill before the LCD
// FIFO underruns.  30 lines tolerates ~1.5 ms.  Cost: 2 x 48 KB of
// contiguous internal DMA RAM, allocated when the panel comes up - after
// WiFi, so it needs CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL >= 192 KB (the
// malloc-immune internal reserve) or the alloc fails with ENOMEM and the
// display stays down.
#define DISPLAY_BOUNCE_LINES        30

// Bounce-refill ISR latency notes:
// The bounce fill runs in the LCD EOF ISR (lcd_rgb_panel_eof_handler ->
// memcpy from PSRAM framebuffer).  esp_lcd registers it WITHOUT
// ESP_INTR_FLAG_IRAM unless CONFIG_LCD_RGB_ISR_IRAM_SAFE, so the ISR lives
// in flash and stops running whenever the cache is disabled - with a PSRAM
// framebuffer + XiP, a cache blackout while the panel is streaming underruns
// it.  On this build nothing disables the cache anymore: FlashFS/WiFi/NVS
// erase-write-read all go through auto-suspend + XIP-from-PSRAM, which keep
// the cache on.  The residue this depth buys tolerance for is different:
// MSPI suspend/resume arbitration windows during long erases (tSUS per
// round) and the simple bandwidth fact that the EOF ISR must copy
// DISPLAY_H_RES*N*2 bytes from PSRAM within one refill period while the
// whole system (XIP code, LVGL, WiFi) reads the same PSRAM.
// Do NOT "fix" this by enabling CONFIG_LCD_RGB_ISR_IRAM_SAFE here: it pulls
// CONFIG_PM_ENABLE (DFS PLL-switch jitter - see hal_cpu.c clock notes) and
// on this board the IRAM-safe path with a PSRAM framebuffer crashed in
// esp_lcd_panel_rgb.c (bounce buffer vs cache-coherency handling).

static esp_lcd_panel_handle_t panel_handle;
static uint16_t * framebuffer;
static uint8_t backlight_level;
static i2c_master_dev_handle_t backlight_dev;

// set once the panel + framebuffer are live; consumers (LVGL port) must
// not touch the framebuffer before this - a failed init (e.g. bounce
// buffer ENOMEM) leaves framebuffer NULL
static bool display_ready;

// i2c_v_write() drops the esp_err_t, which leaves backlight failures
// invisible on the console - talk to the master driver directly here and
// report what the STC8H actually does.
static bool backlight_v_write( uint8_t level ){

    if( level > DISPLAY_BACKLIGHT_MAX ){

        level = DISPLAY_BACKLIGHT_MAX;
    }

    backlight_level = level;

    uint8_t cmd = level;

    esp_err_t err = i2c_master_transmit( backlight_dev, &cmd, 1,
                                         pdMS_TO_TICKS(I2C_TIMEOUT) );

    if( err != ESP_OK ){

        log_v_error_P( PSTR("backlight write %d failed: %s"), level,
                       esp_err_to_name(err) );
    }

    return err == ESP_OK;
}

void hal_display_v_backlight( uint8_t brightness ){

    backlight_v_write( brightness );
}

uint8_t hal_display_u8_backlight( void ){

    return backlight_level;
}

uint16_t * hal_display_u16_framebuffer( void ){

    return framebuffer;
}

void hal_display_v_fill( uint16_t rgb565 ){

    uint32_t * words = (uint32_t *)framebuffer;

    // RGB565: replicate the colour into both halves of every word
    uint32_t pattern = ( (uint32_t)rgb565 << 16 ) | rgb565;

    for( uint32_t i = 0; i < ( DISPLAY_H_RES * DISPLAY_V_RES ) / 2; i++ ){

        words[i] = pattern;
    }
}

void hal_display_v_color_bars( void ){

    static const uint16_t bars[] = {
        0xFFFF, // white
        0xFFE0, // yellow
        0x07FF, // cyan
        0x07E0, // green
        0xF81F, // magenta
        0xF800, // red
        0x001F, // blue
        0x0000  // black
    };

    for( uint16_t y = 0; y < DISPLAY_V_RES; y++ ){

        uint16_t * row = &framebuffer[ y * DISPLAY_H_RES ];

        for( uint16_t x = 0; x < DISPLAY_H_RES; x++ ){

            row[x] = bars[ x / ( DISPLAY_H_RES / cnt_of_array(bars) ) ];
        }
    }
}

void hal_display_v_init( void ){

    esp_err_t ret;

    // board I2C bus (STC8H backlight, GT911, expander): idempotent.
    // 100 kHz to match the vendor factory code (Wire default): the STC8H
    // is a bit-banged I2C slave and ACKed 0x10 at 400 kHz without acting
    // on it (suspected byte-level corruption at that rate)
    i2c_v_init( I2C_BAUD_100K );

    esp_lcd_rgb_panel_config_t panel_config = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings = {
            .pclk_hz = DISPLAY_PIXCLK_HZ,
            .h_res = DISPLAY_H_RES,
            .v_res = DISPLAY_V_RES,
            .hsync_pulse_width = 4,
            .hsync_back_porch = 8,
            .hsync_front_porch = 8,
            .vsync_pulse_width = 4,
            .vsync_back_porch = 8,
            .vsync_front_porch = 8,
            .flags = {
                .pclk_active_neg = true,
            },
        },
        .data_width = 16,
        .bits_per_pixel = 16,
        .num_fbs = 1,
        .bounce_buffer_size_px = DISPLAY_H_RES * DISPLAY_BOUNCE_LINES,
        .sram_trans_align = 4,
        .psram_trans_align = 64,
        .hsync_gpio_num = GPIO_NUM_40,
        .vsync_gpio_num = GPIO_NUM_41,
        .de_gpio_num = GPIO_NUM_42,
        .pclk_gpio_num = GPIO_NUM_39,
        .disp_gpio_num = -1,
        .data_gpio_nums = {
            GPIO_NUM_21, GPIO_NUM_47, GPIO_NUM_48, GPIO_NUM_45,
            GPIO_NUM_38, GPIO_NUM_9,  GPIO_NUM_10, GPIO_NUM_11,
            GPIO_NUM_12, GPIO_NUM_13, GPIO_NUM_14, GPIO_NUM_7,
            GPIO_NUM_17, GPIO_NUM_18, GPIO_NUM_3,  GPIO_NUM_46,
        },
        .flags = {
            .fb_in_psram = true,
        },
    };

    ESP_GOTO_ON_ERROR( esp_lcd_new_rgb_panel( &panel_config, &panel_handle ),
                       err, TAG, "rgb panel create failed" );

    ESP_GOTO_ON_ERROR( esp_lcd_panel_init( panel_handle ),
                       err, TAG, "rgb panel init failed" );

    ESP_GOTO_ON_ERROR( esp_lcd_rgb_panel_get_frame_buffer( panel_handle, 1,
                                                           (void **)&framebuffer ),
                       err, TAG, "framebuffer get failed" );

    hal_display_v_color_bars();

    // no DISP pin on this board (disp_gpio_num = -1): the RGB panel is
    // "always on" and streams the framebuffer continuously after
    // esp_lcd_panel_init, so esp_lcd_panel_disp_on_off would only return
    // ESP_ERR_NOT_SUPPORTED. Light the panel via the STC8H backlight now.
    backlight_dev = i2c_get_dev( STC8H_BACKLIGHT_ADDR );

    if( backlight_dev == NULL ){

        log_v_error_P( PSTR("backlight dev add failed") );
    }

    // HW-verified bring-up requirement: the STC8H's bit-banged I2C slave is
    // left mid-transaction by a firmware reset and then ACKs but IGNORES all
    // commands (frame format irrelevant) until it sees a run of clean
    // STOP-terminated traffic.  An address sweep re-syncs it (~5 ms); only
    // after it do the commands take effect.  Doubles as the bring-up scan
    // (expect 0x30 STC8H, 0x51 BM8563 RTC, 0x5D GT911).
    for( uint8_t addr = 0x08; addr < 0x70; addr++ ){

        if( i2c_b_probe( addr ) ){

            log_v_info_P( PSTR("i2c: 0x%x ACK"), addr );
        }
    }

    backlight_v_write( DISPLAY_BACKLIGHT_DEFAULT );

    log_v_info_P( PSTR("display up: %dx%d fb %p"), DISPLAY_H_RES,
                  DISPLAY_V_RES, framebuffer );

    display_ready = true;

    return;

err:

    log_v_error_P( PSTR("display init failed") );
}

bool hal_display_b_ready( void ){

    return display_ready;
}

void hal_display_v_resync_after_flash_op( void ){

    // No-op since the auto-suspend build (CONFIG_SPI_FLASH_AUTO_SUSPEND).
    //
    // Era note: flash ops used to disable the cache/PSRAM (SPI0) for their
    // whole duration, the RGB DMA streaming the PSRAM framebuffer starved
    // mid-frame, and the DMA had to be realigned afterwards - the IDF vsync
    // handler consumed the flag by restarting the frame from the top.
    //
    // With auto suspend the cache/PSRAM stay live through every erase and
    // program (hardware suspends the flash chip around each SPI0 access),
    // so nothing starves anymore - and the restart itself is now the only
    // visible artifact: esp_lcd_rgb_panel_restart() force-restarts the scan
    // at the next VSYNC_END, once per flash write/erase.  That per-op frame
    // jump is the "glitch" on a healthy pipeline: the mitigation became the
    // disease.  Call sites in hal_flash25.c stay; if auto suspend is ever
    // disabled again, restore the body to:  if( panel_handle ){
    // esp_lcd_rgb_panel_restart( panel_handle ); }
    (void)0;
}

#endif // ENABLE_DISPLAY
