/* Synthetic link-only layout. No startup code or interrupt vectors. */
ENTRY(firmware)
MEMORY
{
    FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 128K
    RAM (rw)   : ORIGIN = 0x20000000, LENGTH = 24K
}
__flash_start = ORIGIN(FLASH);
__flash_end = __flash_start + LENGTH(FLASH);
__sram_start = ORIGIN(RAM);
__sram_end = __sram_start + LENGTH(RAM);

SECTIONS
{
    .text : { *(.text .text.*) *(.rodata .rodata.* .srodata .srodata.*) } > FLASH
    .ARM.exidx : { *(.ARM.exidx*) } > FLASH
    .minit : ALIGN(4)
    {
        __start_init_infos = .;
        KEEP(*(init_infos))
        __stop_init_infos = .;
    } > FLASH
    .data : { *(.data .data.* .sdata .sdata.*) } > RAM AT > FLASH
    .bss (NOLOAD) : { *(.bss .bss.* .sbss .sbss.*) *(COMMON) } > RAM
}
