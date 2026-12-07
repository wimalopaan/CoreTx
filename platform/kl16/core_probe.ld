/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Link-only budget model; not a stock-bootloader image or a reset-vector layout. */
ENTRY(coretx_i6_core_probe)

MEMORY
{
    FLASH (rx) : ORIGIN = 0x00001800, LENGTH = 58K
    RAM (rw)   : ORIGIN = 0x1FFFF800, LENGTH = 8K
}

__flash_size = LENGTH(FLASH);
__ram_size = LENGTH(RAM);
__stack_size = 2K;
__stack_top = ABSOLUTE(ORIGIN(RAM) + LENGTH(RAM));
__stack_limit = __stack_top - __stack_size;

SECTIONS
{
    .text :
    {
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > FLASH

    .ARM.extab :
    {
        *(.ARM.extab*)
    } > FLASH

    .ARM.exidx :
    {
        __exidx_start = .;
        *(.ARM.exidx*)
        __exidx_end = .;
    } > FLASH

    .init_array :
    {
        KEEP(*(.preinit_array* .init_array* .fini_array*))
    } > FLASH

    .data :
    {
        . = ALIGN(4);
        __data_start = .;
        *(.data .data.*)
        . = ALIGN(4);
        __data_end = .;
    } > RAM AT > FLASH
    __data_load = LOADADDR(.data);

    .bss (NOLOAD) :
    {
        . = ALIGN(4);
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(8);
        __bss_end = .;
    } > RAM

    .unexpected_hardware :
    {
        KEEP(*(.isr_vector .interrupts .FlashConfig .flash_config))
    } > FLASH

    /DISCARD/ :
    {
        *(.comment .note.GNU-stack)
    }
}

ASSERT(SIZEOF(.init_array) == 0, "Core probe must not require runtime constructors")
ASSERT(SIZEOF(.unexpected_hardware) == 0, "Core probe must not contain vectors or flash security configuration")
ASSERT(__bss_end <= __stack_limit, "Core probe static RAM overlaps the reserved 2 KiB stack")
