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

#include "system.h"
#include "logging.h"

#include "hal_io.h"
#include "hal_boards.h"
#include "hal_i2c.h"

#include "i2c.h"

// ESP-IDF 5.x i2c_master driver (the replacement for the deprecated legacy
// driver/i2c.h API): one shared master bus, device handles cached per
// 7-bit address, matching the i2c_v_* HAL API.

#include "driver/i2c_master.h"

#define I2C_BUS_TIMEOUT_MS 50

#define N_I2C_ADDRESSES 128

// CrowPanel defaults: the board I2C bus (GT911, STC8H backlight co-MCU,
// button expander)
static gpio_num_t gpio_sda = GPIO_NUM_15;
static gpio_num_t gpio_scl = GPIO_NUM_16;

static uint32_t i2c_clock_speed = 100000;

static i2c_master_bus_handle_t bus_handle;
static i2c_master_dev_handle_t dev_handles[N_I2C_ADDRESSES];

static i2c_master_dev_handle_t get_dev( uint8_t dev_addr ){

    if( bus_handle == NULL ){

        return NULL;
    }

    i2c_master_dev_handle_t dev = dev_handles[dev_addr];

    if( dev == NULL ){

        i2c_device_config_t dev_cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = dev_addr,
            .scl_speed_hz = i2c_clock_speed,
        };

        if( i2c_master_bus_add_device( bus_handle, &dev_cfg, &dev ) != ESP_OK ){

            log_v_error_P( PSTR("I2C add device failed!") );
            return NULL;
        }

        dev_handles[dev_addr] = dev;
    }

    return dev;
}

i2c_master_dev_handle_t i2c_get_dev( uint8_t dev_addr ){

    return get_dev( dev_addr );
}

bool i2c_b_probe( uint8_t dev_addr ){

    if( bus_handle == NULL ){

        return false;
    }

    return i2c_master_probe( bus_handle, dev_addr, I2C_BUS_TIMEOUT_MS ) == ESP_OK;
}

static void create_bus( void ){

    if( bus_handle != NULL ){

        i2c_del_master_bus( bus_handle );
        bus_handle = NULL;
    }

    memset( dev_handles, 0, sizeof(dev_handles) );

    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_MASTER_PORT,
        .sda_io_num = gpio_sda,
        .scl_io_num = gpio_scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };

    if( i2c_new_master_bus( &bus_cfg, &bus_handle ) != ESP_OK ){

        log_v_error_P( PSTR("I2C bus create failed!") );
    }
}

void i2c_v_init( i2c_baud_t8 baud ){

    // match the legacy flow: baud and pins are folded into the bus config
    // before the bus is created; skip recreation if already up
    if( bus_handle != NULL ){

        return;
    }

    i2c_v_set_baud( baud );
    i2c_v_set_pins( CROWPANEL_I2C_SCL, CROWPANEL_I2C_SDA );

    create_bus();
}

void i2c_v_set_pins( uint8_t clock, uint8_t data ){

    gpio_sda = hal_io_i32_get_gpio_num( data );
    gpio_scl = hal_io_i32_get_gpio_num( clock );

    if( bus_handle != NULL ){

        // bus config is immutable in the new API: rebuild it
        create_bus();
    }
}

void i2c_v_set_baud( i2c_baud_t8 baud ){

    if( baud == I2C_BAUD_100K ){

        i2c_clock_speed = 100000;        
    }
    else if( baud == I2C_BAUD_200K ){

        i2c_clock_speed = 200000;        
    }
    else if( baud == I2C_BAUD_300K ){

        i2c_clock_speed = 300000;        
    }
    else if( baud == I2C_BAUD_400K ){

        i2c_clock_speed = 400000;        
    }
    else if( baud == I2C_BAUD_1000K ){

        i2c_clock_speed = 1000000;        
    }

    if( bus_handle != NULL ){

        create_bus();
    }
}

void i2c_v_write( uint8_t dev_addr, const uint8_t *src, uint8_t len ){

    i2c_master_dev_handle_t dev = get_dev( dev_addr );

    if( dev != NULL ){

        i2c_master_transmit( dev, src, len, I2C_BUS_TIMEOUT_MS );
    }
}

void i2c_v_read( uint8_t dev_addr, uint8_t *dst, uint8_t len ){

    i2c_master_dev_handle_t dev = get_dev( dev_addr );

    if( dev != NULL ){

        i2c_master_receive( dev, dst, len, I2C_BUS_TIMEOUT_MS );
    }
}

void i2c_v_mem_write( uint8_t dev_addr, uint16_t mem_addr, uint8_t addr_size, const uint8_t *src, uint8_t len, uint16_t delay_ms ){

    i2c_master_dev_handle_t dev = get_dev( dev_addr );

    if( dev == NULL ){

        return;
    }

    uint8_t buf[255];

    ASSERT( len + addr_size < sizeof(buf) );

    memcpy( buf, &mem_addr, addr_size );
    memcpy( &buf[addr_size], src, len );

    i2c_master_transmit( dev, buf, len + addr_size, I2C_BUS_TIMEOUT_MS );

    if( delay_ms ){

        vTaskDelay( pdMS_TO_TICKS(delay_ms) );
    }
}

void i2c_v_mem_read( uint8_t dev_addr, uint16_t mem_addr, uint8_t addr_size, uint8_t *dst, uint8_t len, uint16_t delay_ms ){

    i2c_master_dev_handle_t dev = get_dev( dev_addr );

    if( dev == NULL ){

        return;
    }

    i2c_master_transmit_receive( dev, (const uint8_t *)&mem_addr, addr_size, dst, len, I2C_BUS_TIMEOUT_MS );

    if( delay_ms ){

        vTaskDelay( pdMS_TO_TICKS(delay_ms) );
    }
}
