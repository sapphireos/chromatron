#ifndef _HAL_BOARDS_H
#define _HAL_BOARDS_H

// ESP32-S3: CrowPanel Advance 5" HMI

#include "boards.h"

#include "hal_io.h"

// CrowPanel Advance 5" (BOARD_TYPE_CROWPANEL_5)

#define CROWPANEL_I2C_SCL       IO_PIN_16_SCL
#define CROWPANEL_I2C_SDA       IO_PIN_15_SDA

// GT911 capacitive touch interrupt (reset is not wired to the ESP32-S3)
#define CROWPANEL_TOUCH_INT     IO_PIN_1_TP_INT

// free GPIO pads (1.5mm test pads on the V1.3 board)
#define CROWPANEL_AUX_0         IO_PIN_35
#define CROWPANEL_AUX_1         IO_PIN_36
#define CROWPANEL_AUX_2         IO_PIN_37

#endif
