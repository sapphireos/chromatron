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


#ifndef _HAL_SPI_H
#define _HAL_SPI_H

#include "driver/spi_master.h"

// ESP32-S3: SPI2_HOST/SPI3_HOST general purpose ports; SPI0 serves
// flash/PSRAM and is not available here. One user port for this milestone;
// SPI3_HOST is spare. No pixel port (see PLAN.md).
#define N_SPI_PORTS 1

// INTERNAL SPI ONLY! USE #defines in target.h for user API work:
#define HAL_SPI_PORT 	SPI2_HOST

// CrowPanel shared SD/wireless bus (SD_CS = IO_PIN_2)
#define HAL_SPI_MISO IO_PIN_4
#define HAL_SPI_MOSI IO_PIN_6
#define HAL_SPI_SCK  IO_PIN_5

#endif
