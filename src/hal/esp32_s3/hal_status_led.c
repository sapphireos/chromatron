/*
//
//     This file is part of the Sapphire Operating System.
//
//     ESP32-S3 / CrowPanel Advance 5: the board has no usable status LEDs
//     (the backlight is driven through the STC8H co-MCU and the only test
//     pads are GPIO 35/36/37).  The esp32_s3 board defines DISABLE_STATUS_LED;
//     status_led.c still calls hal_status_led_v_init(), so keep a no-op here.
//
*/

#include "system.h"
#include "hal_status_led.h"

void hal_status_led_v_init( void ){

}

void status_led_v_set( uint8_t state, uint8_t led ){

    // no LEDs on CrowPanel (board defines DISABLE_STATUS_LED)
}
