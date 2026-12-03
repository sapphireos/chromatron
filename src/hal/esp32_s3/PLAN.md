# ESP32-S3 Port Plan

Port of the Sapphire/Chromatron firmware to the **CrowPanel Advance 5" HMI**
(Elecrow ESP32-S3 board). This HAL is fully self-contained: everything it needs,
including its own ESP-IDF build, lives under this folder. The top-level
`src/hal/esp-idf` (IDF 4.4.2, used by `hal_esp32`) is **not modified**.

Target hardware: `CrowPanel-Advance-5-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480/`
(repo root), hardware revision V1.3.

## Scope (current milestone)

In scope:

- Boot: S3 second-stage Chromatron loader (`loader_esp32_s3`), Chromatron
  bootloader protocols kept intact.
- **Display**: ST7262 800x480 16-bit RGB parallel panel via `esp_lcd`
  (LCD_CAM), framebuffer in octal PSRAM. GT911 capacitive touch over I2C.
- **I2C**: master on `IO15=SDA, IO16=SCL` (GT911, STC8H1K28 co-MCU @0x30,
  button I/O expander).
- **SPI**: master driver (external device use; SD card socket shares the bus).
- **UART**: console / cmd usart on UART0 via the onboard USB-UART bridge.
- WiFi/UDP stack bring-up to the extent SapphireOS core requires it
  (`hal_wifi.c` port; the 45 KB file is the main API-delta risk —
  `esp_netif`/`esp_event`/`esp_wifi` on IDF 5.x).

Out of scope for now:

- **Pixel/LED driver** — no `hal_pixel.c` in this HAL; pixel modules stay
  disabled in `target.h` (decision pending: omit vs. no-op stub so
  `lib_chromatron` links). The board has no pixel connector; free GPIOs for a
  future output are IO35/36/37 (test pads only).
- Audio (INMP441 mic / speaker), SD card, battery reporting (sensors live on
  the STC8H's ADCs), backlight control beyond panel init, LVGL/UI stack.

## Key decisions

1. **IDF 5.x as a private subtree (Option A).** The classic ESP32 HAL stays on
   the vendored IDF 4.4.2 fork. This HAL gets its own IDF **v5.3.x LTS**
   "idf_as_lib" build under `esp32_s3/esp-idf/`. Reasons: mature `esp_lcd`
   RGB path (bounce buffers, PSRAM framebuffer), 80/120M octal PSRAM support,
   and ESP32-S3 **rev v1.1 silicon cannot boot on IDF < 5.2**.

   **No source patches on the v5 base.** The 4.4 fork's local commits were
   audited; none needs porting:
   - *Turn off WPA3* — 4.4-specific crash bug (`sdkconfig` only); WPA3 works
     on 5.x, leave it enabled.
   - *ARP table 64* — sizing only (default 8 is too few for our UDP peer
     count); in 5.x this is `CONFIG_LWIP_ARP_TABLE_SIZE` in sdkconfig.
   - *Sockets/IPv6/FD_SETSIZE tuning* — needed 4.4 Kconfig edits only because
     values were hardcoded in `lwipopts.h`; all plain Kconfig on 5.x.
   - *I2C timeout fix* — the only true source patch (legacy `driver/i2c.c`,
     espressif/esp-idf#4999); moot — S3 uses the new `i2c_master` driver.
   - *Flash DIO (U4WDH QIO workaround)* — board-specific; revisit against the
     CrowPanel 16 MB part (dio is the default in our elf2image flags anyway).
   - *DHCP_RESTORE_LAST_IP* — sdkconfig diff, carried forward.
   - Power-save debug commits / QIO flip-flops — dead churn, dropped.

   Result: **vanilla v5.3.x tag + a small reviewable sdkconfig diff**, not a
   patched fork branch.

2. **Toolchain**: `esp-14.2.0` GCC, `xtensa-esp32s3-elf-*`, installed under
   `TOOLS_DIR`. New `TOOLCHAIN: "ESP32S3"` branch in
   `python/chromatron/sapphire/buildtools/core.py` (CC/BINTOOLS,
   `xtensa-esp32s3-elf-{size,nm}`, `esptool --chip esp32s3`, elf2image with
   `--flash_mode dio --flash_freq 40m --flash_size 16MB`, load flows). The
   existing `ESP32` / `ESP32_bootloader` branches are untouched.

3. **Bootloader: new `loader_esp32_s3`, same architecture and protocols.**
   The existing loader is a stock second-stage IDF bootloader with the
   Chromatron protocol injected between `bootloader_init()` and
   `bootloader_utility_load_boot_image()`. The protocol layer
   (`main.c` flow, `loader.c` CRC/length/recovery logic, `crc.h` conventions,
   `boot_data` handoff) ports essentially verbatim; see *Bootloader port
   notes* below.

4. **Flash offsets stay protocol-compatible.** S3 ROM loads the second stage
   from `0x0` (classic ESP32: `0x1000`), partition table stays `0x8000`, app
   stays `0x10000` — `FW_SPI_START_OFFSET` and the on-flash image layout are
   unchanged. Loader budget grows to 32 KB (`0x0..0x8000`) vs the 28 KB
   classic constraint.

5. **The "external" flash protocol is NOT a second chip.** ESP modules execute
   from a memory-mapped SPI flash; the data sections are reachable with normal
   raw SPI flash commands (`bootloader_flash_read` / `spi_flash_read/write/
   erase`), bypassing cache/mmap. `hal_flash25.c` on the ESP32 already uses
   exactly this. So the backup-FW partition and its recovery path live in the
   S3 module's own 16 MB flash data sections and port 1:1 — no protocol
   storage changes needed.

## Layout

```
src/hal/esp32_s3/
├── esp-idf/                      # PRISTINE vendored ESP-IDF v5.3.2 release
│   │                             #   source - zero modifications (git-clean);
│   │                             #   components/esp_wifi/lib/esp32s3/*.a etc.
│   │                             #   are consumed as-is from the stock tree
├── chromatron_lib/               # idf_as_lib project (kept OUTSIDE the IDF
│   │                             #   tree): build/** = prebuilt esp32s3
│   │                             #   archives (incl. esp_lcd)
├── esp32s3_chromatron.ld         # generated linker script (recipe step 5)
├── chromatron_build_s3.sh        # regeneration recipe; IDF toolchain cache
│                                 #   lives in .idf-tools/ here
├── hal_*.c/h                     # S3 HAL sources (no hal_pixel.c)
├── hal_display.c/h               # NEW: esp_lcd RGB panel + GT911 touch
├── settings.json                 # PROJ_NAME: hal_esp32_s3, fresh FWID
├── target.h
└── PLAN.md                       # this file

targets/esp32_s3/
├── settings.json                 # TOOLCHAIN: ESP32S3, v5 include/link lines
└── esp32s3.project.ld

src/bootloaders/loader_esp32_s3/  # ported loader (see notes)
targets/esp32_s3_boot/            # loader target settings + S3 bootloader ld
```

The vanilla IDF v5.3.x checkout (plus an sdkconfig diff — see Key decisions
#1) stays outside the repo (pinned download or submodule); this folder carries
only headers + `.a` + `.ld` artifacts, the same relationship
`src/hal/esp32/esp-idf/` has to today's fork.

## Hardware reference (V1.3 schematic + factory code)

Module: **ESP32-S3-WROOM-1-N16R8** — 16 MB flash, 8 MB octal PSRAM.
Vendor samples run PSRAM at 80M (IDF 5.1 sdkconfig) with a patched 120M
option (`ESP32S3_120M/`).

### Internal flash layout (LVGL-era, verified 2026-11-26)

Two overlapping layouts share the 16 MB part; they must be kept disjoint:

* **IDF partition table** @ `0x8000` — shipped by the loader project
  (`src/bootloaders/loader_esp32_s3/partitions.csv` →
  `partition-table.espbin`, regenerate with
  `esp-idf/components/partition_table/gen_esp32part.py --offset 0x8000`).
  Current table: nvs 24 K @ 0x9000, phy 4 K @ 0xF000, **factory 4032 K @
  0x10000** (ends 0x400000). No coredump partition: the old
  IDF-singleapp-derived table put one at 0x100000, *inside* the Sapphire FW
  slot, and sized factory 0xF0000 — the 1.15 MB LVGL image then tripped
  `Image length N doesn't fit in partition length 983040`.
* **Sapphire flash-FS** (`src/sapphireos/flash_fs_partitions.h`, sized from
  `FLASH_FS_FIRMWARE_0_SIZE_KB` in target.h) — slot 0 starts at `0x1000`
  and contains the IDF table (0x8000) and the factory app (0x10000); the
  loader image itself lives at `0x0`, below the slot. With the slot at
  **4 MB**: last 4 KB = `BOOTLOADER_INFO_BLOCK` = `0x400000`; EEPROM/KV
  128 K @ `0x401000`; file system from `0x421000`.

Invariants: factory partition end ≤ `BOOTLOADER_INFO_BLOCK`; app image ≤
`FW_MAX_SIZE` (slot − 4 K, loader-enforced); nothing in the IDF table may
reach EEPROM/FS start. Growing `FLASH_FS_FIRMWARE_0_SIZE_KB` moves the
EEPROM/FS regions and loses persisted KV (wifi creds) — the 1 MB→2 MB bump
moved EEPROM 0x101000→0x201000, 2 MB→4 MB moved it to 0x401000 (a ~1.15 MB
app flashed against the old slot would sit on top of EEPROM and its own
info block → silent boot loop: "Starting main app…" → RTC_SW_SYS_RST). Bootloader rebuild is mandatory
after such a change (`loader.c` compiles these constants in).
Reflash set after layout changes: `0x0 main.bin` (the S3 loader image
replaces the whole 1st+2nd stage at 0x0 - NOT the classic 0x1000)
`0x8000 partition-table.espbin` + app `0x10000 firmware.bin`.


| Pins | Function |
| --- | --- |
| 3, 7, 9–14, 17, 18, 21, 38, 45–48 | LCD RGB565 data (16-bit) |
| 39 / 40 / 41 / 42 | LCD PCLK / HSYNC / VSYNC / DE |
| 15 / 16 | I2C SDA / SCL (also on external header P2.4/P2.5) |
| 1 | GT911 TP_INT |
| 0 | BOOT button / SD_CS |
| 2 | W_CS (SD / wireless-module CS) |
| 4 / 5 / 6 | SPI/I2S bus: SD card, mic DOUT/BCLK/LRCLK |
| 19 / 20 | RX_IRQ / TX_CE (wireless addon), 2nd-mic pins, outputs in factory code |
| 8 | W_BUSY (wireless addon busy) |
| RXD0 / TXD0 | UART0 → USB-UART bridge |
| 35, 36, 37 | **free** — tied only to 1.5 mm test pads |
| — | no status LEDs usable; no addressable-pixel connector |

Co-MCU: STC8H1K28 on I2C @0x30 owns backlight (via MT9201 boost), buzzer,
speaker amp, battery/charge ADCs; BM8563 RTC @0x51 and GT911 @0x5d share the
bus (HW-verified scan). Backlight is HW-verified working: single command byte
on I2C, scale 0 (off) .. 0x10 (full) per the factory firmware boot command
and its PWM() level table - NOT a 0-245 duty (the Lesson04 `250` is demo
churn). The STC8H is bit-banged I2C: it ACKs at 400 kHz but ignores payloads
there; run the bus at 100 kHz like the factory code does. After an ESP
firmware reset the slave FSM is left mid-transaction and ACKs-then-ignores
even at 100 kHz until it sees a run of clean STOP-terminated traffic -
hal_display_v_init() does an address sweep first to resync it (HW-verified:
write-without-sweep = dark panel, sweep-then-write = lit).

## Workstreams

> **Status (build integration complete):** `./build_chromatron_esp32_s3.sh` builds,
> links, and post-processes `sapphire + hal_esp32_s3 + chromatron_no_led` end to
> end (size/nm/elf2image `--chip esp32s3`/checksum/CRC/kv-index scan/package —
> full parity with the esp32 post-process output). Key placements: `.fwinfo` +
> kv/service sections are FIRST in `.flash.text` (patched into
> `src/hal/esp32_s3/esp32s3_chromatron.ld`; the patch is re-applied by
> `chromatron_build_s3.sh` on regeneration), so `FW_INFO_ADDR = FW_LOAD_ADDR =
> 0x42000020` (S3 flash MMU text origin, = FLASH_START 0x42000000 +
> FW_INFO_ADDRESS 0x20 in target.h). Open runtime items before trusting
> hardware: (a) `ffs_fw.c`/`keyvalue.c` read flash via `FLASH_START + file
> offset` linear mapping — only page-aligned on S3, must be reworked to
> esp_flash_read/mmap; (b) image bss is ~500 KB — verify placement vs internal
> SRAM (~393 KB) and route big buffers (memory heap, future framebuffer) to
> PSRAM. Bootloader: `./build_chromatron_esp32_s3_loader.sh` builds
> `loader_esp32_s3` (28 KB image, entry `call_start_cpu0` overridden in the
> loader's main.c — IDF's libmain.a is not linked). BOOTDATA handoff reserved
> at 0x3FCDB6F0 (top of app DRAM minus 16: `dram0_0_seg` shrunk in
> `esp32s3_chromatron.ld`, region `.bootdata` defined in both
> `targets/esp32_s3/esp32s3.project.ld` and
> `targets/esp32_s3_boot/esp32s3.bootloader.ld`; verified same address in
> both maps). Loader link follows the classic-ESP32 split: IDF boot archives
> (bootloader_support/log/spi_flash/micro-ecc/esp_bootloader_format) + app
> archives for everything else, full app sdkconfig dir for headers.


### 1. Build system (`python/chromatron/sapphire/buildtools/core.py`)

- [ ] `ESP32S3` TOOLCHAIN branch: GCC14 paths, binutils, `--chip esp32s3`
      elf2image / image_info / write_flash (16 MB, dio/40m).
- [ ] Loader flow: write at `0x0`, partition table `0x8000`.
- [ ] Firmware packaging: re-verify the `firmware_image[0x17]` patch +
      checksum/CRC-append flow against an S3 image (esptool v3.3 vendored at
      repo root supports `esp32s3`).
- [ ] No changes to AVR/ARM/XTENSA/ESP32/ESP32_bootloader/SIM branches.

### 2. IDF 5.3 lib tree

- [ ] Base: **vanilla IDF v5.3.x tag** — no fork branch, no source patches
      (audit in Key decisions #1). Carry the tuning as an sdkconfig diff:
      `CONFIG_LWIP_ARP_TABLE_SIZE=64` (default 8 is too few for our UDP peer
      count), socket limits / IPv6-off / FD_SETSIZE-safe counts,
      `CONFIG_LWIP_DHCP_RESTORE_LAST_IP`.
- [ ] `chromatron_build_s3.sh`: `IDF_TARGET=esp32s3` idf_as_lib build,
      sdkconfig: octal PSRAM (80M first; 120M is a later option), 16 MB
      flash, `CONFIG_BOOTLOADER_LOG_LEVEL_NONE=y` (lesson from the 4.4 loader
      size fit), esp_lcd component ENABLED (the 4.4 build never included it).
- [ ] Vendor artifacts + `esp32s3.rom*.ld`, `esp32s3.peripherals.ld`,
      `xt_hal`, `esp32s3_chromatron.ld` (adapt `esp32_chromatron.ld`).

### 3. Target + board

- [ ] `targets/esp32_s3/settings.json` (v5 include paths:
      `components/soc/esp32s3/include`, `esp32s3/include`, hal + lwip +
      efuse + xtensa esp32s3 dirs; link against the s3 archives incl.
      `libesp_lcd.a`).
- [ ] `esp32s3.project.ld` (from the esp32 one; S3 memory map: D/IRAM at
      `0x3fc..` / `0x4037..`/`0x403C..`; `FW_LOAD_ADDR` moves to S3 DRAM —
      `0x400d0018` is classic-only).
- [ ] `targets/boards.json`: `"esp32_s3"` entry; new `BOARD_TYPE_CROWPANEL_5`
      in `hal_boards.h`; `DISABLE_STATUS_LED`.

### 4. HAL sources

- [ ] `hal_io.c/h`: full S3 GPIO table (0–48), CrowPanel pin map above.
- [ ] `hal_usart.c`: UART0 console (near-verbatim port).
- [ ] `hal_i2c.c`: IDF 5.x legacy `driver/i2c.h` is deprecated → use the new
      `i2c_master` driver (new API); GT911 + STC8H clients.
- [ ] `hal_spi.c`: `spi_master` API is stable 4.4→5.x; near-verbatim.
- [ ] `hal_display.c` (NEW): `esp_lcd_rgb_panel` init from vendor reference
      (`waveshare_rgb_lcd_port.c`), PSRAM framebuffer (768 KB @16bpp),
      backlight-on via STC8H; GT911 touch (hand-rolled I2C or
      `esp_lcd_touch` managed component — decide during bring-up).
- [ ] `hal_cpu.c`: startup/reset source (`rtc_get_reset_reason(0)` → S3 reset
      reasons), FW info address, `esp32/…` includes → `esp32s3/…`/`soc/…`.
- [ ] `hal_flash25.c` / FFS / NVM: same raw-SPI data-section access on the
      internal 16 MB flash; partition layout for 16 MB.
- [ ] `hal_wifi.c`: port to 5.x (esp_netif/esp_event already used; remove the
      `tcpip_adapter` straggler; check `esp_wifi_set_config` shape).
- [ ] Omit/stub: pixel, pwm(LEDC), i2s, onewire(RMT), adc as needed by core
      link; `target.h` disables the corresponding modules.

### 5. Bootloader (`loader_esp32_s3`)

- [ ] Base on the IDF 5.3 S3 **bootloader component** (link, don't copy
      `bootloader_init.c` — kills the 4.4 source drift; DPORT/RWDT code is
      classic-only anyway).
- [ ] Port `main.c` protocol flow + `loader.c` verbatim (CRC-aug-CCITT
      `crc==0` convention, u32 length at `FW_SPI_START_OFFSET + 0x18`,
      backup-partition recovery loop, `LDR_CMD_*`/`LDR_STATUS_*`,
      `boot_data` BOOTDATA handoff — app-side placement must match the new
      linker script).
- [ ] `ldr_v_read_partition_data` / `ldr_u32_read_partition_length` on
      internal-flash data sections via `bootloader_flash_read` (same protocol,
      same access class as `hal_flash25` — this is one memory-mapped SPI
      flash; data regions are read/written with raw SPI commands).
- [ ] Reset source → S3 API; watchdog: S3 RWDT equivalents; LEDs: mute
      (`boot_io.c`) — board has none.
- [ ] `esp32s3.bootloader.ld` from IDF 5.3's; budget 32 KB at `0x0`;
      verify `CONFIG_BOOTLOADER_LOG_LEVEL_NONE` keeps it well under.
- [ ] **Verify the internal-CRC length convention numerically** (the
      un-resolved SESSION_NOTES item) before trusting a good flash — done
      fresh on S3, no legacy to stay bug-compatible with.
- [ ] Regenerate `idf_stubs.c` against 5.3.

### 6. Bring-up order

- [ ] `esptool --chip esp32s3 chip_id` on the real board → silicon revision
      (decides nothing now that we're on 5.3, but confirms flash/PSRAM parts)
      and `flash_id`.
- [ ] Console/trace → flash detect + FFS → I2C scan (expect 0x30 STC8H,
      0x5D GT911, expander) → backlight + static pattern on panel → touch →
      SPI → WiFi/UDP.

## Open questions

1. PSRAM target speed: 80M (IDF-pinned default) vs 120M (vendor's patched
   bundle) — try 80M first; 120M is a pin-remap/PSRAM-config exercise later.
2. GT911 RST wiring: factory examples pass `rst=-1`; confirm whether the
   expander holds touch reset, else init ordering matters.
3. Pixel output for a future milestone: IO35/36/37 test pads vs the HY2.54
   expansion connector (shares SD/SPI pins) — hardware decision.
4. Whether `lib_chromatron`/gfx link cleanly with pixel support compiled out,
   or need a no-op `hal_pixel` stub.
5. Board type id value for the CrowPanel board in the FFS board-type field.
