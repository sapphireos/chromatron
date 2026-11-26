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

#ifndef _HAL_DISPLAY_H
#define _HAL_DISPLAY_H

// CrowPanel Advance 5" HMI: ST7262 800x480 RGB565 parallel panel driven by
// esp_lcd RGB (LCD_CAM), framebuffer in octal PSRAM, backlight controlled by
// the STC8H1K28 co-MCU on the board I2C bus at address 0x30 (one duty byte,
// 0 = off, vendor spec 0-245).  See src/hal/esp32_s3/PLAN.md.

#include <stdint.h>
#include <stdbool.h>

#ifdef ENABLE_DISPLAY

#define DISPLAY_H_RES               800
#define DISPLAY_V_RES               480

// backlight duty ceiling used by the vendor firmware (STC8H accepts 0-245)
#define DISPLAY_BACKLIGHT_MAX       245
#define DISPLAY_BACKLIGHT_DEFAULT   200

// init: PSRAM framebuffer + panel + backlight on + colour-bar test pattern
void hal_display_v_init( void );

// backlight duty: 0 = off, > DISPLAY_BACKLIGHT_MAX is clamped
void hal_display_v_backlight( uint8_t brightness );

uint8_t hal_display_u8_backlight( void );

// direct framebuffer access (RGB565, row-major, DISPLAY_H_RES stride).
// The RGB panel DMA refreshes the panel from this buffer continuously.
uint16_t * hal_display_u16_framebuffer( void );

// simple draws (operate on the framebuffer; visible immediately)
void hal_display_v_fill( uint16_t rgb565 );
void hal_display_v_color_bars( void );

#endif // ENABLE_DISPLAY

#endif // _HAL_DISPLAY_H
