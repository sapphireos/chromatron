
/*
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
 */

#ifndef _BOARDS_H
#define _BOARDS_H

#include "boards.h"

#define BOARD_TYPE_UNKNOWN                  0
#define BOARD_TYPE_CHROMATRON32_v0_0        1
#define BOARD_TYPE_CHROMATRON32_v0_1        2
#define BOARD_TYPE_WROVER_KIT               3
#define BOARD_TYPE_ELITE                    4 // Elite and Charger3
#define BOARD_TYPE_ESP32_MINI_BUTTONS       5
#define BOARD_TYPE_CHARGER_3_1              6 // Charger3.1
#define BOARD_TYPE_2025                     7 // 2025 board
#define BOARD_TYPE_CROWPANEL_5              8 // CrowPanel Advance 5" HMI (ESP32-S3)

#define BOARD_TYPE_COUNT                    9

#define BOARD_TYPE_UNSET                    0xff

#endif
