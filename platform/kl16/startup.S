/* SPDX-License-Identifier: GPL-2.0-or-later */
.syntax unified
.cpu cortex-m0plus
.thumb

.section .isr_vector, "a", %progbits
.global coretx_i6_vectors
coretx_i6_vectors:
    .word __stack_top
    .word Reset_Handler
    .rept 46
    .word Default_Handler
    .endr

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
    ldr r3, [r0]
    str r3, [r1]
    adds r0, #4
    adds r1, #4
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
