/*
 * Linker fragment for the ESP32-S3 second stage bootloader (CrowPanel).
 *
 * Linked after the IDF scripts: esp32s3.peripherals.ld, esp32s3.rom*.ld,
 * components/bootloader/subproject/main/ld/esp32s3/bootloader.ld and
 * bootloader.rom.ld (see targets/esp32_s3_boot/settings.json).
 *
 * The only project-level addition is the BOOTDATA loader/app handoff block:
 * 16 bytes reserved at the very top of the app's usable DRAM
 * (SRAM_DRAM_END - 16 = 0x3FCDB6F0, where SRAM_DRAM_END =
 * 0x403CB700 - (0x40378000 - 0x3FC88000) is the start of the bootloader's
 * iram_loader_seg DRAM mirror, i.e. the end of the app's dram0_0_seg before
 * it was shrunk by 16 bytes). This mirrors the classic ESP32
 * dram0_boot_seg (top of DRAM - 16) arrangement in
 * targets/esp32_boot/esp32.bootloader.ld. The identical MEMORY/SECTIONS
 * block appears in targets/esp32_s3/esp32s3.project.ld so the app and the
 * loader agree on the address (src/sapphireos/boot_data.h, ".bootdata").
 */

MEMORY
{
  dram0_boot_seg (RW) : org = (0x403CB700 - (0x40378000 - 0x3FC88000)) - 16, len = 16
}

SECTIONS
{
  .bootdata (NOLOAD):
  {
    _sbootdata = .;        /* create a global symbol at bootdata start */
    *(.bootdata)           /* .bootdata sections */
    *(.bootdata*)          /* .bootdata* sections */
    . = ALIGN(4);
    _ebootdata = .;        /* define a global symbol at bootdata end */
  } >dram0_boot_seg
}
