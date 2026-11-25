/*
//     SapphireOS loader_esp32_s3 boot_io
//
//     The CrowPanel Advance 5 has no usable status LEDs; the led calls from
//     the loader protocol flow are no-ops here (kept as separate functions so
//     loader.c/main.c match the esp32 loader verbatim).
*/

#include "system.h"
#include "status_led.h"

void ldr_v_set_green_led( void ){

}

void ldr_v_clear_green_led( void ){

}

void ldr_v_set_yellow_led( void ){

}

void ldr_v_clear_yellow_led( void ){

}

void ldr_v_set_red_led( void ){

}

void ldr_v_clear_red_led( void ){

}
