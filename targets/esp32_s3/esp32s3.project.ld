/*
 * Project linker fragment for the ESP32-S3 target (CrowPanel Advance 5").
 *
 * Appended after esp32s3_chromatron.ld (the generated memory+sections base,
 * see src/hal/esp32_s3/esp-idf). The classic-ESP32 sibling
 * (targets/esp32/esp32.project.ld) carries project-level placements here.
 *
 * BOOTDATA loader/app handoff: 16 bytes at the very top of app-usable DRAM,
 * 0x3FCDB6F0. The base script shrinks dram0_0_seg by the same 16 bytes (see
 * chromatron_build_s3.sh), and targets/esp32_s3_boot/esp32s3.bootloader.ld
 * declares the identical region so loader_esp32_s3 and the app agree on the
 * address (src/sapphireos/boot_data.h, ".bootdata").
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
  } > dram0_boot_seg
}
