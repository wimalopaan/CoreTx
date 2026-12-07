/* SPDX-License-Identifier: GPL-2.0-or-later */
ENTRY(Reset_Handler)

MEMORY
{
    HEADER (rx) : ORIGIN = 0x1800, LENGTH = 0xF80
    SIGNATURE (r) : ORIGIN = 0x2780, LENGTH = 16
    FLASH (rx) : ORIGIN = 0x2800, LENGTH = 0xD7FD
    RAM (rw) : ORIGIN = 0x1FFFF800, LENGTH = 8K
}

__flash_size = 58K;
__ram_size = LENGTH(RAM);
__stack_size = 2K;
__stack_top = ABSOLUTE(ORIGIN(RAM) + LENGTH(RAM));
__stack_limit = __stack_top - __stack_size;

SECTIONS
{
    .isr_vector : { KEEP(*(.isr_vector)) } > HEADER
    .startup : { KEEP(*(.startup)) } > HEADER
    .signature : { KEEP(*(.signature)) } > SIGNATURE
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
    .unexpected_hardware : { KEEP(*(.FlashConfig .flash_config .interrupts)) } > FLASH
    /DISCARD/ : { *(.comment .note.GNU-stack) }
}

ASSERT(SIZEOF(.isr_vector) == 192, "FS-i6 requires 48 application vector entries")
ASSERT(ADDR(.isr_vector) == 0x1800, "FS-i6 application must preserve the original bootloader")
ASSERT(SIZEOF(.signature) == 16, "FS-i6 requires its 16-byte boot metadata at 0x2780")
ASSERT(SIZEOF(.init_array) == 0, "FS-i6 diagnostic does not run runtime constructors")
ASSERT(SIZEOF(.unexpected_hardware) == 0, "FS-i6 diagnostic must not contain bootloader/security sections")
ASSERT(__bss_end <= __stack_limit, "FS-i6 static RAM overlaps the reserved 2 KiB stack")
