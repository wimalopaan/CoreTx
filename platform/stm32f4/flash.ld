/* SPDX-License-Identifier: GPL-2.0-or-later */
ENTRY(Reset_Handler)
MEMORY
{
    FLASH (rx) : ORIGIN = 0x08008000, LENGTH = 480K
    RAM (rw)   : ORIGIN = 0x20000000, LENGTH = 128K
    CCM (rw)   : ORIGIN = 0x10000000, LENGTH = 64K
}
__flash_size = LENGTH(FLASH);
__ram_size = LENGTH(RAM);
__ccm_size = LENGTH(CCM);
__stack_size = 8K;
__stack_top = ORIGIN(RAM) + LENGTH(RAM);
__stack_limit = __stack_top - __stack_size;
SECTIONS
{
    .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
    .edgetx_compat : { KEEP(*(.edgetx_compat)) } > FLASH
    .text : { *(.text .text.* .rodata .rodata.*) } > FLASH
    .ARM.extab : { *(.ARM.extab .ARM.extab.*) } > FLASH
    .ARM.exidx : { *(.ARM.exidx .ARM.exidx.*) } > FLASH
    .init_array : { KEEP(*(.preinit_array* .init_array* .fini_array*)) } > FLASH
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
        *(.bss .bss.* COMMON)
        . = ALIGN(8);
        __bss_end = .;
    } > RAM
    .ccm_bss (NOLOAD) :
    {
        . = ALIGN(4);
        __ccm_bss_start = .;
        *(.ccm_bss .ccm_bss.*)
        . = ALIGN(4);
        __ccm_bss_end = .;
    } > CCM
    /DISCARD/ : { *(.comment .note.GNU-stack) }
}
ASSERT(ADDR(.isr_vector) == 0x08008000, "F407 application must preserve the bootloader")
ASSERT(SIZEOF(.isr_vector) == 392, "F407 requires 98 vector entries")
ASSERT(SIZEOF(.edgetx_compat) == 0 ||
       ADDR(.edgetx_compat) + SIZEOF(.edgetx_compat) <= ORIGIN(FLASH) + 1024,
       "EdgeTX searches for the model tag in the first KiB of the application")
ASSERT(SIZEOF(.init_array) == 0, "Use constexpr/constinit globals")
ASSERT(__bss_end <= __stack_limit, "F407 static RAM overlaps the stack")
