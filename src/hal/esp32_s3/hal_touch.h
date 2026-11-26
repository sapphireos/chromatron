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

#ifndef _HAL_TOUCH_H
#define _HAL_TOUCH_H

// GT911 capacitive touch (CrowPanel Advance 5"), I2C @0x5d on the board bus
// shared with the STC8H backlight co-MCU.  Polled (no INT wiring needed;
// TP_INT on IO1 stays unused for now).  See src/hal/esp32_s3/PLAN.md.

#include <stdint.h>
#include <stdbool.h>

#ifdef ENABLE_TOUCH

// start the poll thread; logs the controller ID (expect "GT91")
void hal_touch_v_init( void );

// Snapshot of the primary (first) contact.  Returns TRUE while a finger is
// down; x/y in panel coordinates (0..DISPLAY_H_RES-1 / 0..DISPLAY_V_RES-1).
bool hal_touch_b_get( uint16_t *x, uint16_t *y );

#endif // ENABLE_TOUCH

#endif // _HAL_TOUCH_H
