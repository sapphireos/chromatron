/*
//
//     This file is part of the Sapphire Operating System.
//
//     ESP32-S3 bring-up: minimal WiFi HAL.
//
//     ENABLE_WIFI is currently off in target.h, so the OS wifi layer is
//     compiled out, but device_db.c calls wifi_i8_rssi() unconditionally.
//     The full hal_wifi port (from src/hal/esp32/hal_wifi.c, with the
//     removed tcpip_adapter API replaced by esp_netif) is workstream 6;
//     replace this file when it lands.
//
*/

#include "system.h"
#include "wifi.h"

int8_t wifi_i8_rssi( void ){

    return 0;
}
