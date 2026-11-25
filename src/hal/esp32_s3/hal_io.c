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

#include "cpu.h"

#include "system.h"
#include "target.h"
#include "flash_fs.h"
#include "hal_boards.h"

#include "hal_io.h"

#ifndef BOOTLOADER
static io_mode_t8 io_modes[IO_PIN_COUNT];
#endif

static const gpio_num_t gpios_crowpanel_5[IO_PIN_COUNT] = {
    GPIO_NUM_15, // IO_PIN_15_SDA   
    GPIO_NUM_16, // IO_PIN_16_SCL   
    GPIO_NUM_1,  // IO_PIN_1_TP_INT 
    GPIO_NUM_35, // IO_PIN_35       
    GPIO_NUM_36, // IO_PIN_36       
    GPIO_NUM_37, // IO_PIN_37       
    GPIO_NUM_0,  // IO_PIN_0_BOOT   
    GPIO_NUM_2,  // IO_PIN_2        
    GPIO_NUM_4,  // IO_PIN_4        
    GPIO_NUM_5,  // IO_PIN_5        
    GPIO_NUM_6,  // IO_PIN_6        
    GPIO_NUM_8,  // IO_PIN_8        
    GPIO_NUM_19, // IO_PIN_19       
    GPIO_NUM_20, // IO_PIN_20       
};

static io_int_handler_t int_handlers[IO_PIN_COUNT];

static const gpio_num_t *gpios = gpios_crowpanel_5;

int32_t hal_io_i32_get_gpio_num( uint8_t pin ){

    #ifndef BOOTLOADER
    ASSERT( pin < IO_PIN_COUNT );

    return gpios[pin];

    #else

    return -1;

    #endif
}

bool hal_io_b_is_board_type_known( void ){

    uint8_t board = ffs_u8_read_board_type();

    if( board == BOARD_TYPE_UNKNOWN ){

        return FALSE;
    }
    else if( board >= BOARD_TYPE_COUNT ){

        return FALSE;
    }

    return TRUE;
}

void io_v_init( void ){

    // check board type
    uint8_t board = ffs_u8_read_board_type();

    if( board == BOARD_TYPE_CROWPANEL_5 ){

        gpios = gpios_crowpanel_5;
    }
    else{

        trace_printf("Unknown board type, setting default IO map.\r\n");
    }
}

uint8_t io_u8_get_board_rev( void ){

    return 0;
}


void io_v_set_mode( uint8_t pin, io_mode_t8 mode ){

    #ifndef BOOTLOADER

    ASSERT( pin < IO_PIN_COUNT );

    io_modes[pin] = mode;

    gpio_num_t gpio = gpios[pin];

    // need to reset pin first to initialize it.
    gpio_reset_pin( gpio );

    if( mode == IO_MODE_INPUT ){

        gpio_set_direction( gpio, GPIO_MODE_INPUT );
        gpio_set_pull_mode( gpio, GPIO_FLOATING );
    }
    else if( mode == IO_MODE_INPUT_PULLUP ){

        gpio_set_direction( gpio, GPIO_MODE_INPUT );
        gpio_set_pull_mode( gpio, GPIO_PULLUP_ONLY );
    }
    else if( mode == IO_MODE_INPUT_PULLDOWN ){

        gpio_set_direction( gpio, GPIO_MODE_INPUT );
        gpio_set_pull_mode( gpio, GPIO_PULLDOWN_ONLY );
    }
    else if( mode == IO_MODE_OUTPUT ){

        gpio_set_direction( gpio, GPIO_MODE_OUTPUT );   
    }
    else if( mode == IO_MODE_OUTPUT_OPEN_DRAIN ){

        gpio_set_direction( gpio, GPIO_MODE_OUTPUT_OD );   
    }
    else{

        ASSERT( FALSE );
    }

    #endif
}


io_mode_t8 io_u8_get_mode( uint8_t pin ){
	
    #ifndef BOOTLOADER
    ASSERT( pin < IO_PIN_COUNT );
    
    return io_modes[pin];	

    #else
    return 0;
    #endif
}

void io_v_digital_write( uint8_t pin, bool state ){

    gpio_num_t gpio = gpios[pin];

    #ifndef BOOTLOADER
    ASSERT( pin < IO_PIN_COUNT );
    
    gpio_set_level( gpio, state );	
    #else

    gpio_set_direction( gpio, GPIO_MODE_OUTPUT );
    gpio_set_level( gpio, state );

    #endif
}

bool io_b_digital_read( uint8_t pin ){
    
    #ifndef BOOTLOADER
    ASSERT( pin < IO_PIN_COUNT );

    gpio_num_t gpio = gpios[pin];
    
    return gpio_get_level( gpio );
    #else
    return FALSE;
    #endif
}

bool io_b_button_down( void ){

    // CrowPanel: the BOOT button (GPIO 0) is usable at reset time only;
    // no front-panel button is wired to a GPIO on V1.3 (buttons hang off
    // the STC8H co-MCU / I2C expander)
    return gpio_get_level( GPIO_NUM_0 ) == 0 ? TRUE : FALSE;
}

void io_v_disable_jtag( void ){

}

static void IRAM_ATTR gpio_interrupt_handler(void *args)
{
    int pin = (int)args;

    int_handlers[pin]();
}

void io_v_enable_interrupt(
    uint8_t int_number,
    io_int_handler_t handler,
    io_int_mode_t8 mode )
{
    #ifndef BOOTLOADER

    ASSERT( int_number < IO_PIN_COUNT );
    gpio_num_t gpio = gpios[int_number];

    gpio_int_type_t int_type = GPIO_INTR_DISABLE;

    if( mode == IO_INT_LOW ){

        int_type = GPIO_INTR_LOW_LEVEL;
    }
    else if( mode == IO_INT_CHANGE ){

        int_type = GPIO_INTR_ANYEDGE;
    }
    else if( mode == IO_INT_FALLING ){

        int_type = GPIO_INTR_NEGEDGE;
    }
    else if( mode == IO_INT_RISING ){

        int_type = GPIO_INTR_POSEDGE;
    }

    gpio_set_intr_type( gpio, int_type );

    int_handlers[int_number] = handler;

    gpio_install_isr_service( 0 );
    gpio_isr_handler_add( gpio, gpio_interrupt_handler, (void *)(uint32_t)int_number );

    #endif
}

void io_v_disable_interrupt( uint8_t int_number )
{

}
