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

#ifndef _HAL_I2C_H
#define _HAL_I2C_H

#include <stdint.h>
#include <stdbool.h>

#define I2C_MASTER_PORT 	I2C_NUM_0

#define I2C_TIMEOUT 100

// s3 bring-up helpers (hal-internal, new i2c_master driver specific):
// typed device handle on the shared bus (lazy-registered) and an ACK probe
struct i2c_master_dev_t;
typedef struct i2c_master_dev_t *i2c_master_dev_handle_t;
i2c_master_dev_handle_t i2c_get_dev( uint8_t dev_addr );
bool i2c_b_probe( uint8_t dev_addr );

#endif
