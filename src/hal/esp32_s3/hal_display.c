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

#ifdef ENABLE_DISPLAY

#include "esp_check.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_lcd_panel_ops.h"

static const char *TAG = "display";

#define STC8H_BACKLIGHT_ADDR        0x30

// vendor reference: 16 MHz pixel clock, active-neg PCLK, 4/8/8 porches
#define DISPLAY_PIXCLK_HZ           ( 16 * 1000 * 1000 )

// DMA bounce buffer height in lines (internal DMA-capable RAM:
// DISPLAY_H_RES * N * 2 bytes); refills are ISR-driven
#define DISPLAY_BOUNCE_LINES        10

static esp_lcd_panel_handle_t panel_handle;
static uint16_t * framebuffer;
static uint8_t backlight_level;

static void backlight_v_write( uint8_t level ){

    if( level > DISPLAY_BACKLIGHT_MAX ){

        level = DISPLAY_BACKLIGHT_MAX;
    }

    backlight_level = level;

    i2c_v_write( STC8H_BACKLIGHT_ADDR, &level, 1 );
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

    // board I2C bus (STC8H backlight, GT911, expander): idempotent
    i2c_v_init( I2C_BAUD_400K );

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
    backlight_v_write( DISPLAY_BACKLIGHT_DEFAULT );

    log_v_info_P( PSTR("display up: %dx%d fb %p"), DISPLAY_H_RES,
                  DISPLAY_V_RES, framebuffer );

    return;

err:

    log_v_error_P( PSTR("display init failed") );
}

#endif // ENABLE_DISPLAY
