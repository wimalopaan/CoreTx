/* SPDX-License-Identifier: GPL-2.0-or-later */
.syntax unified
.cpu cortex-m0plus
.thumb

.section .isr_vector, "a", %progbits
.global coretx_i6_vectors
coretx_i6_vectors:
    .word __stack_top
    .word Reset_Handler
#if defined(CORETX_I6_UART_TRANSFER) && CORETX_I6_UART_TRANSFER
    .rept 14
    .word Default_Handler
    .endr
#if CORETX_CRSF
    .word DMA0_IRQHandler
#else
    .word Default_Handler
#endif
    .word Default_Handler
    .word DMA2_IRQHandler
    .rept 29
    .word Default_Handler
    .endr
#else
    .rept 46
    .word Default_Handler
    .endr
#endif

.section .startup, "ax", %progbits
.global Reset_Handler
.type Reset_Handler, %function
.thumb_func
Reset_Handler:
    cpsid i
    ldr r0, =__stack_top
    msr msp, r0
    movs r0, #0
    msr control, r0
    isb
    ldr r0, =0xE000E010
    movs r1, #0
    str r1, [r0]
    ldr r0, =0xE000E180
    mvns r1, r1
    str r1, [r0]
    ldr r0, =0xE000E280
    str r1, [r0]
    ldr r0, =0xE000ED08
    ldr r1, =coretx_i6_vectors
    str r1, [r0]
    dsb
    isb
    bl coretx_i6_safe_pins
    ldr r0, =__data_load
    ldr r1, =__data_start
    ldr r2, =__data_end
1:
    cmp r1, r2
    bcs 2f
    ldrb r3, [r0]
    strb r3, [r1]
    adds r0, #1
    adds r1, #1
    b 1b
2:
    ldr r1, =__bss_start
    ldr r2, =__bss_end
    movs r3, #0
3:
    cmp r1, r2
    bcs 4f
    str r3, [r1]
    adds r1, #4
    b 3b
4:
    bl coretx_i6_main
    b Default_Handler
.size Reset_Handler, . - Reset_Handler

.global Default_Handler
.type Default_Handler, %function
.thumb_func
Default_Handler:
    cpsid i
    ldr r0, =__stack_top
    msr msp, r0
    bl coretx_i6_fault
    b .
.size Default_Handler, . - Default_Handler

.section .kl16_flash_config, "a", %progbits
    .fill 12, 1, 0xff
    /* FSEC keeps SWD open; FOPT disables NMI so PTA4 works as LCD chip select from reset. */
    .byte 0xfe, 0xfb, 0xff, 0xff
