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


#ifndef _HAL_IO_H
#define _HAL_IO_H 

#include "system.h"
#include "io_intf.h"
#include "driver/gpio.h"
#include "driver/rtc_io.h"

// CrowPanel Advance 5" HMI (ESP32-S3-WROOM-1-N16R8)
//
// The RGB panel pins (3, 7, 9-14, 17, 18, 21, 38, 39, 40, 41, 42, 45-48) are
// owned by hal_display and are intentionally NOT exposed here.
//
// Strapping pins: 0 (boot), 3/45/46 (owned by panel), 44 (RXD0). GPIO 19/20
// are the module USB D-/D+ pads, reused on this board by the wireless-addon
// flow-control nets - touch with care.

#define IO_PIN_15_SDA			0
#define IO_PIN_16_SCL			1
#define IO_PIN_1_TP_INT			2
#define IO_PIN_35				3
#define IO_PIN_36				4
#define IO_PIN_37				5
#define IO_PIN_0_BOOT			6
#define IO_PIN_2				7
#define IO_PIN_4				8
#define IO_PIN_5				9
#define IO_PIN_6				10
#define IO_PIN_8				11
#define IO_PIN_19				12
#define IO_PIN_20				13

#define IO_PIN_COUNT			14

#define IO_PIN_DEBUG			IO_PIN_35

int32_t hal_io_i32_get_gpio_num( uint8_t pin );

bool hal_io_b_is_board_type_known( void );

#endif
