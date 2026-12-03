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

#ifndef _LV_PORT_H
#define _LV_PORT_H

// LVGL 9.3 (lvgl/) integration for the CrowPanel Advance 5":
// display renders into the hal_display RGB framebuffer, pointer input comes
// from hal_touch (GT911), lv_timer_handler runs on one SapphireOS thread.
// Config lives in src/hal/esp32_s3/lv_conf.h.

#ifdef ENABLE_LVGL

// lv_init + display/indev drivers + startup demo screen + handler thread.
// Call after hal_display_v_init() and hal_touch_v_init().
void hal_lvgl_v_init( void );

#endif // ENABLE_LVGL

#endif // _LV_PORT_H
