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

#ifndef HAL_CMD_USART_H
#define HAL_CMD_USART_H

#include "usart_bauds.h"
#include "cmd_usart.h"

#include "udp.h"

#include "driver/gpio.h"
#include "driver/uart.h"

#define HAL_CMD_UART UART_NUM_0

#define HAL_CMD_RX_BUF_SIZE 256

// ROM/debug UART routing per chip: classic ESP32 U0TXD/U0RXD = GPIO1/3;
// ESP32-S3 U0TXD/U0RXD = GPIO43/44 (onboard USB-UART bridge). uart_set_pin
// with these values is a no-op on both - the command UART must stay on the
// ROM console routing, shared with trace output.
#define HAL_CMD_TXD GPIO_NUM_43
#define HAL_CMD_RXD GPIO_NUM_44

void hal_cmd_usart_v_init( void );

#endif
