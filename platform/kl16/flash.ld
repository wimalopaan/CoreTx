/* SPDX-License-Identifier: GPL-2.0-or-later */
ENTRY(Reset_Handler)

MEMORY
{
    FLASH (rx) : ORIGIN = 0x00000000, LENGTH = 64K
    RAM (rw) : ORIGIN = 0x1FFFF800, LENGTH = 8K
}

__flash_size = LENGTH(FLASH);
__ram_size = LENGTH(RAM);
__stack_size = 2K;
__stack_top = ABSOLUTE(ORIGIN(RAM) + LENGTH(RAM));
__stack_limit = __stack_top - __stack_size;

SECTIONS
{
    .isr_vector ORIGIN(FLASH) : { KEEP(*(.isr_vector)) } > FLASH
    .startup : { KEEP(*(.startup)) } > FLASH
    .early_rodata : { *(.kl16_early_rodata) } > FLASH
    .flash_config 0x400 : { KEEP(*(.kl16_flash_config)) } > FLASH
    .text :
    {
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > FLASH
    .ARM.extab : { *(.ARM.extab*) } > FLASH
    .ARM.exidx :
    {
        __exidx_start = .;
        *(.ARM.exidx*)
        __exidx_end = .;
    } > FLASH
    .init_array : { KEEP(*(.preinit_array* .init_array* .fini_array*)) } > FLASH
    /* No padding directives here: objcopy must not see an empty loadable RAM section. */
    .data : { *(.data .data.*) } > RAM AT > FLASH
    __data_start = ADDR(.data);
    __data_end = __data_start + SIZEOF(.data);
    __data_load = LOADADDR(.data);
    .bss (NOLOAD) :
    {
        . = ALIGN(4);
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(8);
        __bss_end = .;
        /* Retain the RF restart marker across a COP reset. */
        *(.noinit .noinit.*)
        __static_ram_end = .;
    } > RAM
    .unexpected_hardware : { KEEP(*(.FlashConfig .flash_config .interrupts .signature)) } > FLASH
    /DISCARD/ : { *(.comment .note.GNU-stack) }
}

ASSERT(SIZEOF(.isr_vector) == 192, "FS-i6 requires 48 reset vector entries")
ASSERT(ADDR(.startup) + SIZEOF(.startup) <= ADDR(.flash_config), "FS-i6 startup overlaps the flash configuration")
ASSERT(ADDR(.early_rodata) + SIZEOF(.early_rodata) <= ADDR(.flash_config), "FS-i6 early constants overlap the flash configuration")
ASSERT(SIZEOF(.flash_config) == 16, "FS-i6 requires one 16-byte flash configuration field")
ASSERT(SIZEOF(.init_array) == 0, "FS-i6 does not run runtime constructors")
ASSERT(SIZEOF(.unexpected_hardware) == 0, "FS-i6 must not contain extra bootloader/security sections")
ASSERT(__static_ram_end <= __stack_limit, "FS-i6 static RAM overlaps the reserved 2 KiB stack")
