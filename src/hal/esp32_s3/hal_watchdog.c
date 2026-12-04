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


#include "system.h"
#include "hal_cpu.h"
#include "os_irq.h"
#include "hal_watchdog.h"
#include "watchdog.h"
#include "esp_task_wdt.h"

void esp_task_wdt_isr_user_handler( void ){

    // we can't assert here because it will take too long
    // and the *interrupt* watchdog will trigger.
        

    // trace_printf("WATCHDOG!\r\n");

    // ASSERT( 0 );
}

// IDF5 TWDT is task based and initialized by startup code
// (CONFIG_ESP_TASK_WDT_INIT=y). SapphireOS calls wdg_v_reset() from its
// init/FFS loops long before sys_v_init_watchdog() subscribes the scheduler
// task; on classic IDF4 the TWDT did not exist yet at that point, so those
// resets were harmless. On IDF5 they would flood the log with
// "task not found", so track the subscription and no-op until enabled.
static bool wdt_subscribed;

void wdg_v_reset( void ){

    #ifndef BOOTLOADER
    if( wdt_subscribed ){

        esp_task_wdt_reset();
    }
    #endif
}

void wdg_v_enable( wdg_timeout_t8 timeout, wdg_flags_t8 flags ){

    #ifndef BOOTLOADER
    // Do NOT esp_task_wdt_reconfigure() here: it unscribes the idle tasks
    // (idle_core_mask = 0) while the compile-time idle hook keeps resetting
    // them ("task not found" spam), and reconfiguring while the watchdog is
    // live corrupts its entry list (idle-hook LoadProhibited crash loop).
    // Just subscribe this task.
    esp_err_t err = esp_task_wdt_add( NULL );
    // ESP_ERR_INVALID_STATE = already subscribed: still armed.
    wdt_subscribed = ( err == ESP_OK || err == ESP_ERR_INVALID_STATE );
    #endif
}

void wdg_v_disable( void ){

    #ifndef BOOTLOADER
    // sapphire_i8_init() calls sys_v_disable_watchdog() on every boot, long
    // before wdg_v_enable() subscribes us; esp_task_wdt_delete() on an
    // un-subscribed task logs "task not found" (IDF task_wdt delete_entry).
    if( wdt_subscribed ){

        wdt_subscribed = false;
        esp_task_wdt_delete( NULL );
    }
    #endif
}
