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

// GT911 capacitive touch controller (CrowPanel Advance 5", I2C @0x5d).
// Polled register access; transaction shape and register map from the vendor
// TAMC_GT911 library (example/V1.2_and_V1.3/Arduino/libraries/gt911-arduino):
// 16-bit register address MSB-first, STOP between address write and data
// phase, status byte acked with 0 after a point read.

#include "system.h"
#include "config.h"
#include "logging.h"
#include "threading.h"
#include "timers.h"
#include "i2c.h"

#include "hal_touch.h"
#include "hal_i2c.h"

#ifdef ENABLE_TOUCH

#define GT911_ADDR                0x5d

// product ID ("GT91" + revision char) / coord status / first point
#define GT911_REG_ID              0x8047
#define GT911_REG_POINT_INFO      0x814E
#define GT911_REG_POINT_1         0x814F
#define GT911_POINT_STRIDE        8
#define GT911_MAX_POINTS          5

// Poll every 10 ms = 1 OS tick (FREERTOS_HZ=100). Matches the GT911's own
// ~10 ms scan refresh, so the poll almost never waits for fresh data: press
// edges reach LVGL ~10 ms earlier than the old 20 ms poll. Cost is one
// 1-byte status read (~0.5 ms on the 100 kHz bus) per poll.
#define TOUCH_POLL_MS             10

// raw controller coords map 1:1 onto panel pixels (HW-verified four-corner
// sweep: TL(12,18) TR(791,14) BR(773,472) BL(26,473), center(371,237) - no
// swap, no mirror; the LGFX reference's width-x/y-height transform is that
// library's convention, not this panel's)
static volatile uint16_t touch_x;
static volatile uint16_t touch_y;
static volatile uint8_t touch_count;
static volatile uint32_t touch_press_ms;

static void gt911_read( uint16_t reg, uint8_t *dst, uint8_t len ){

    // MSB-first register address, STOP, then data phase (matches the vendor
    // lib; the OS i2c_v_mem_* helpers memcpy the address little-endian and
    // would send it LSB-first here)
    uint8_t addr[2] = { (uint8_t)(reg >> 8), (uint8_t)reg };

    i2c_v_write( GT911_ADDR, addr, sizeof(addr) );
    i2c_v_read( GT911_ADDR, dst, len );
}

static void gt911_write( uint16_t reg, uint8_t value ){

    uint8_t buf[3] = { (uint8_t)(reg >> 8), (uint8_t)reg, value };

    i2c_v_write( GT911_ADDR, buf, sizeof(buf) );
}

static PT_THREAD( touch_poll_thread( pt_t *pt, void *state ) )
{
PT_BEGIN( pt );

    while(1){

        thread_v_set_alarm( thread_u32_get_alarm() + TOUCH_POLL_MS );
        THREAD_WAIT_WHILE( pt, thread_b_alarm_set() );

        uint8_t info;
        gt911_read( GT911_REG_POINT_INFO, &info, 1 );

        // bit7 buffer ready, bits 3:0 contact count
        if( ! ( info & 0x80 ) ){

            // no fresh data: keep publishing the last state (GT911 holds
            // the point registers until the buffer refills)
            continue;
        }

        uint8_t count = info & 0x0F;

        if( count > 0 && count <= GT911_MAX_POINTS ){

            uint8_t points[GT911_MAX_POINTS * GT911_POINT_STRIDE];
            gt911_read( GT911_REG_POINT_1, points,
                        count * GT911_POINT_STRIDE );

            uint16_t x = points[1] | ( (uint16_t)points[2] << 8 );
            uint16_t y = points[3] | ( (uint16_t)points[4] << 8 );

            uint8_t was_down = touch_count > 0;

            touch_x = x;
            touch_y = y;
            touch_count = count;

            if( ! was_down ){

                touch_press_ms = tmr_u32_get_system_time_ms();

                // bring-up verification: every new press logs its position
                // (four-corner test at calibration time)
                log_v_info_P( PSTR("touch: %d,%d (%d pt)"), x, y, count );
            }

            gt911_write( GT911_REG_POINT_INFO, 0 );
        }
        else{
            // finger(s) up
            if( touch_count > 0 ){

                log_v_info_P( PSTR("touch up: %lu ms"),
                              tmr_u32_elapsed_time_ms(touch_press_ms) );
            }

            touch_count = 0;

            gt911_write( GT911_REG_POINT_INFO, 0 );
        }
    }

PT_END( pt );
}

void hal_touch_v_init( void ){

    // board I2C bus (shared with the STC8H backlight): idempotent, 100 kHz
    i2c_v_init( I2C_BAUD_100K );

    if( ! i2c_b_probe( GT911_ADDR ) ){

        log_v_error_P( PSTR("touch: no GT911 at 0x%x"), GT911_ADDR );

        return;
    }

    uint8_t id[5] = { 0 };
    gt911_read( GT911_REG_ID, id, 4 );

    log_v_info_P( PSTR("touch: ID %s"), (char *)id );

    thread_t_create( touch_poll_thread,
                     PSTR("touch"),
                     0,
                     0 );
}

bool hal_touch_b_get( uint16_t *x, uint16_t *y ){

    if( touch_count == 0 ){

        return false;
    }

    // atomic enough: sample under a snapshot of count (word-sized)
    *x = touch_x;
    *y = touch_y;

    return true;
}

#endif // ENABLE_TOUCH
