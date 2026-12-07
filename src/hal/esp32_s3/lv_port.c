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

// LVGL 9.3 port glue for the CrowPanel Advance 5" (see lv_port.h, lv_conf.h).
// Partial-render model: LVGL draws into two PSRAM draw buffers and the flush
// callback memcpy-copies complete areas into the panel framebuffer that the
// RGB DMA scans continuously (hal_display.c).  Touch arrives through
// hal_touch_b_get() polled at panel-refresh-independent rate by the GT911
// thread; here it is sampled on demand by the indev read callback.

// File-wide guard: the loader build compiles (never links) the HAL library
// with the boot board include set, which lacks these IDF headers (same
// pattern classic HAL uses for its BOOTLOADER-guarded files).  Must sit
// after system.h (it includes target.h, where ENABLE_LVGL lives) - and the
// IDF includes below must stay inside the guard: in the loader build the
// boot target defines ESP32S3 but not ESP32, so bool.h takes its typedef
// branch and collides with stdbool.h pulled in by any IDF header.
#include "system.h"
#if defined(ENABLE_LVGL) && !defined(BOOTLOADER)

#include <stdlib.h>
#include <string.h>

#include <esp_timer.h>

#include "config.h"
#include "logging.h"
#include "threading.h"
#include "timers.h"

#include "lvgl.h"

#include "hal_display.h"
#include "hal_touch.h"
#include "lv_port.h"
#include "wifi.h"
#ifdef ENABLE_TIME_NTP
#include "time_ntp.h"
#endif

#ifdef ENABLE_LVGL

// lv_timer_handler() period: LVGL docs ask for <= LV_DEF_REFR_PERIOD (33 ms);
// 10 ms additionally services the 10 ms indev read timer (touch latency,
// see hal_lvgl_v_init) on time
#define LVGL_HANDLER_MS           10

// indev read timer period (press-edge detection): LVGL 9.3 creates it at
// LV_DEF_REFR_PERIOD and has no lv_indev_set_period(); we reprogram the
// timer directly. Matches TOUCH_POLL_MS in hal_touch.c.
#define LVGL_INDEV_READ_MS        10

// draw buffer height in rows (partial mode); x2 buffers, RGB565.
// 800 * 60 * 2 = ~94 KB each, malloc() lands in PSRAM (SPIRAM_USE_MALLOC)
#define LVGL_BUF_LINES            60

static lv_display_t * disp;
static lv_indev_t * indev;

// last touched point: on release LVGL still wants the final coordinates
static uint16_t last_x;
static uint16_t last_y;

static uint32_t lvgl_tick_ms( void ){

    return (uint32_t)( esp_timer_get_time() / 1000 );
}

static void v_flush( lv_display_t * d, const lv_area_t * area, uint8_t * px_map ){

    uint16_t * fb = hal_display_u16_framebuffer();

    if( fb == NULL ){

        // display init failed (e.g. bounce-buffer ENOMEM): drop flushed
        // areas instead of memcpy'ing into a NULL framebuffer
        lv_display_flush_ready( d );
        return;
    }

    uint32_t w = (uint32_t)lv_area_get_width( area );

    for( int32_t y = area->y1; y <= area->y2; y++ ){

        memcpy( &fb[y * DISPLAY_H_RES + area->x1],
                px_map + (uint32_t)( y - area->y1 ) * w * sizeof(uint16_t),
                w * sizeof(uint16_t) );
    }

    lv_display_flush_ready( d );
}

static void v_touch_read( lv_indev_t * d, lv_indev_data_t * data ){

    uint16_t x;
    uint16_t y;

    if( hal_touch_b_get( &x, &y ) ){

        last_x = x;
        last_y = y;

        data->state = LV_INDEV_STATE_PRESSED;
    }
    else{
        data->state = LV_INDEV_STATE_RELEASED;
    }

    data->point.x = last_x;
    data->point.y = last_y;
}

static void v_dimmer_cb( lv_event_t * e ){

    hal_display_v_backlight( (uint8_t)lv_slider_get_value(
                                 lv_event_get_target( e ) ) );
}

// ---------------------------------------------------------------------------
// demo screen: 3 vertical bar meters (left), 2x2 stat grid (center),
// 2 vertical sliders (right: backlight + signal gain).  The bars/numbers are
// fed from simulated sensors (integer lv_trigo_sin walk, no float) scaled by
// the gain slider; the dimmer cell mirrors the real HAL backlight level.
// Fixed coords on purpose - FLEX/GRID layouts are off in lv_conf.h (size).

#define DEMO_BARS       3
#define DEMO_METER_MAX  100

// bottom status bar (ntp time + wifi state); demo widgets are laid out
// above it (STATUS_BAR_H/2 up from center)
#define STATUS_BAR_H    40

static lv_obj_t * meter_bar[DEMO_BARS];
static lv_obj_t * meter_val[DEMO_BARS];
static lv_obj_t * dimmer_val;
static lv_obj_t * gain_slider;
static lv_obj_t * status_time;
static lv_obj_t * status_wifi;

static void v_demo_timer_cb( lv_timer_t * t ){

    static uint16_t phase;

    phase += 5;

    int32_t gain = lv_slider_get_value( gain_slider );

    for( int i = 0; i < DEMO_BARS; i++ ){

        // 0..100 sine walk, 120 deg apart per meter
        int32_t raw = 50 + ( lv_trigo_sin( (int16_t)(phase * 3 + i * 120) ) / 20 );

        int32_t val = ( raw * gain ) / 100;

        lv_bar_set_value( meter_bar[i], val, LV_ANIM_ON );
        lv_label_set_text_fmt( meter_val[i], "%d", ( int )val );
    }

    // mirror the actual HAL backlight, not the slider position: proves the
    // round trip even if the STC8H ignores a write
    lv_label_set_text_fmt( dimmer_val, "%d",
                           ( int )( ( hal_display_u8_backlight() * 100 ) /
                                    DISPLAY_BACKLIGHT_MAX ) );
}

// 1 Hz status bar update: ntp time of day (tz-adjusted, "--:--:--" until
// synced) + wifi state.  Runs on the lvgl thread like all lv_* calls.
static void v_status_timer_cb( lv_timer_t * t ){

#ifdef ENABLE_TIME_NTP
    if( ntp_b_is_sync() ){

        ntp_ts_t now = ntp_t_local_now();
        uint32_t tod = now.seconds % 86400;

        lv_label_set_text_fmt( status_time, "%02u:%02u:%02u",
                               tod / 3600, ( tod % 3600 ) / 60, tod % 60 );
    }
#endif

#ifdef ENABLE_WIFI
    if( wifi_b_ap_mode() ){

        lv_label_set_text( status_wifi, "wifi: AP" );
    }
    else if( wifi_b_connected() ){

        char ssid[WIFI_SSID_LEN];
        wifi_v_get_ssid( ssid );

        lv_label_set_text_fmt( status_wifi, "%s  %d dBm",
                               ssid, ( int )wifi_i8_rssi() );
    }
    else{

        lv_label_set_text( status_wifi, "wifi: down" );
    }
#else
    ( void )t;
#endif
}

static void v_status_bar_build( lv_obj_t * scr ){

    lv_obj_t * bar = lv_obj_create( scr );
    lv_obj_set_size( bar, LV_PCT( 100 ), STATUS_BAR_H );
    lv_obj_align( bar, LV_ALIGN_BOTTOM_MID, 0, 0 );
    lv_obj_set_style_bg_color( bar, lv_color_hex( 0x1b2233 ), 0 );
    lv_obj_set_style_radius( bar, 0, 0 );
    lv_obj_set_style_border_width( bar, 0, 0 );
    lv_obj_set_style_pad_all( bar, 0, 0 );
    lv_obj_set_scrollbar_mode( bar, LV_SCROLLBAR_MODE_OFF );

    status_time = lv_label_create( bar );
    lv_label_set_text( status_time, "--:--:--" );
    lv_obj_align( status_time, LV_ALIGN_LEFT_MID, 16, 0 );

    status_wifi = lv_label_create( bar );
    lv_label_set_text( status_wifi, "wifi: ..." );
    lv_obj_align( status_wifi, LV_ALIGN_RIGHT_MID, -16, 0 );
}

static void v_meter_build( lv_obj_t * scr, int index ){

    lv_obj_t * bar = lv_bar_create( scr );
    lv_bar_set_orientation( bar, LV_BAR_ORIENTATION_VERTICAL );
    lv_bar_set_range( bar, 0, DEMO_METER_MAX );
    lv_obj_set_size( bar, 36, 300 );
    lv_obj_align( bar, LV_ALIGN_LEFT_MID, 30 + index * 60, -( STATUS_BAR_H / 2 ) );
    meter_bar[index] = bar;
}

static void v_stat_cell( lv_obj_t * scr, int index, const char * caption,
                         lv_obj_t ** value_out ){

    // 2x2 grid: cells 180x140, 20 px apart, between the bars and sliders
    static const int16_t x_of[4] = { 230, 430, 230, 430 };
    static const int16_t y_of[4] = { 80, 80, 240, 240 };

    lv_obj_t * cell = lv_obj_create( scr );
    lv_obj_set_size( cell, 180, 140 );
    lv_obj_align( cell, LV_ALIGN_TOP_LEFT, x_of[index], y_of[index] );
    lv_obj_set_style_bg_color( cell, lv_color_hex( 0x1b2233 ), 0 );
    lv_obj_set_style_radius( cell, 10, 0 );
    lv_obj_set_style_border_width( cell, 0, 0 );
    lv_obj_set_style_pad_all( cell, 0, 0 );
    lv_obj_set_scrollbar_mode( cell, LV_SCROLLBAR_MODE_OFF );

    lv_obj_t * cap = lv_label_create( cell );
    lv_label_set_text( cap, caption );
    lv_obj_align( cap, LV_ALIGN_TOP_MID, 0, 12 );

    lv_obj_t * val = lv_label_create( cell );
    lv_label_set_text( val, "0" );
    lv_obj_set_style_text_font( val, &lv_font_montserrat_24, 0 );
    lv_obj_align( val, LV_ALIGN_BOTTOM_MID, 0, -16 );

    *value_out = val;
}

static lv_obj_t * v_vslider_build( lv_obj_t * scr, int32_t x_off,
                                   int32_t max, int32_t value,
                                   const char * caption,
                                   lv_event_cb_t cb ){

    lv_obj_t * slider = lv_slider_create( scr );
    lv_slider_set_orientation( slider, LV_SLIDER_ORIENTATION_VERTICAL );
    lv_obj_set_size( slider, 28, 300 );
    lv_obj_align( slider, LV_ALIGN_RIGHT_MID, x_off, -( STATUS_BAR_H / 2 ) );
    lv_slider_set_range( slider, 0, max );
    lv_slider_set_value( slider, value, LV_ANIM_OFF );

    if( cb ){

        lv_obj_add_event_cb( slider, cb, LV_EVENT_VALUE_CHANGED, 0 );
    }

    lv_obj_t * cap = lv_label_create( scr );
    lv_label_set_text( cap, caption );
    lv_obj_align( cap, LV_ALIGN_BOTTOM_RIGHT, x_off + 14, -20 - STATUS_BAR_H );

    return slider;
}

static void v_build_ui( void ){

    lv_obj_t * scr = lv_screen_active();
    lv_obj_set_style_bg_color( scr, lv_color_hex( 0x10141f ), 0 );

    lv_obj_t * title = lv_label_create( scr );
    lv_label_set_text( title, "CrowPanel \xc2\xb7 LVGL 9.3" );
    lv_obj_set_style_text_font( title, &lv_font_montserrat_24, 0 );
    lv_obj_align( title, LV_ALIGN_TOP_MID, 0, 24 );

    for( int i = 0; i < DEMO_BARS; i++ ){

        v_meter_build( scr, i );
    }

    v_stat_cell( scr, 0, "METER 1", &meter_val[0] );
    v_stat_cell( scr, 1, "METER 2", &meter_val[1] );
    v_stat_cell( scr, 2, "METER 3", &meter_val[2] );
    v_stat_cell( scr, 3, "DIMMER %", &dimmer_val );

    // right edge: backlight (drives the STC8H) + simulated-signal gain
    v_vslider_build( scr, -120, DISPLAY_BACKLIGHT_MAX,
                     hal_display_u8_backlight(), "DIM", v_dimmer_cb );

    gain_slider = v_vslider_build( scr, -48, DEMO_METER_MAX, 80,
                                   "GAIN", 0 );

    v_status_bar_build( scr );
    v_status_timer_cb( 0 ); // paint immediately, don't wait for the first tick

    lv_timer_create( v_status_timer_cb, 1000, 0 );
    lv_timer_create( v_demo_timer_cb, 100, 0 );
}

static PT_THREAD( lvgl_thread( pt_t *pt, void * state ) )
{
PT_BEGIN( pt );

    while(1){

        thread_v_set_alarm( thread_u32_get_alarm() + LVGL_HANDLER_MS );
        THREAD_WAIT_WHILE( pt, thread_b_alarm_set() );

        lv_timer_handler();
    }

PT_END( pt );
}

void hal_lvgl_v_init( void ){

    lv_init();

    lv_tick_set_cb( lvgl_tick_ms );

    disp = lv_display_create( DISPLAY_H_RES, DISPLAY_V_RES );
    lv_display_set_color_format( disp, LV_COLOR_FORMAT_RGB565 );

    uint32_t buf_size = DISPLAY_H_RES * LVGL_BUF_LINES * sizeof(uint16_t);

    void * buf1 = malloc( buf_size );
    void * buf2 = malloc( buf_size );

    if( buf1 == 0 || buf2 == 0 ){

        log_v_error_P( PSTR("lvgl: draw buffer alloc failed") );

        return;
    }

    lv_display_set_buffers( disp, buf1, buf2, buf_size,
                            LV_DISPLAY_RENDER_MODE_PARTIAL );
    lv_display_set_flush_cb( disp, v_flush );

    indev = lv_indev_create();
    lv_indev_set_type( indev, LV_INDEV_TYPE_POINTER );
    lv_indev_set_read_cb( indev, v_touch_read );

    // touch latency (Tier A): read the 10 ms-fresh hal_touch cache every
    // 10 ms instead of the default LV_DEF_REFR_PERIOD (33 ms) - a press is
    // noticed ~11 ms (avg) earlier. lv_timer_handler() runs every
    // LVGL_HANDLER_MS so it services this on time.
    lv_timer_set_period( lv_indev_get_read_timer( indev ),
                         LVGL_INDEV_READ_MS );

    v_build_ui();

    // paint the first frame now so the UI replaces the colour bars
    // immediately instead of after the first thread slot
    lv_timer_handler();

    thread_t_create( lvgl_thread,
                     PSTR("lvgl"),
                     0,
                     0 );

    log_v_info_P( PSTR("lvgl: %dx%d ready"), DISPLAY_H_RES, DISPLAY_V_RES );
}

#endif // ENABLE_LVGL

#endif // ENABLE_LVGL && !BOOTLOADER
