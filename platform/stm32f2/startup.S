/* SPDX-License-Identifier: GPL-2.0-or-later */
.syntax unified
.cpu cortex-m3
.thumb

.section .isr_vector, "a", %progbits
.global vector_table
vector_table:
    .word __stack_top
    .word Reset_Handler
    .rept 52
    .word Default_Handler
    .endr
    .word USART2_IRQHandler
    .rept 28
    .word Default_Handler
    .endr
    .word OTG_FS_IRQHandler
    .rept 13
    .word Default_Handler
    .endr

.section .text.Reset_Handler, "ax", %progbits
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
    ldr r1, =0xE000E010
    str r0, [r1]
    ldr r1, =0xE000ED08
    ldr r2, =vector_table
    str r2, [r1]
    ldr r1, =0xE000E180
    ldr r2, =0xE000E280
    mvns r3, r0
    .rept 3
    str r3, [r1], #4
    str r3, [r2], #4
    .endr
    dsb
    isb
    ldr r0, =__data_start
    ldr r1, =__data_end
    ldr r2, =__data_load
1:
    cmp r0, r1
    bhs 2f
    ldr r3, [r2], #4
    str r3, [r0], #4
    b 1b
2:
    ldr r0, =__bss_start
    ldr r1, =__bss_end
    movs r2, #0
3:
    cmp r0, r1
    bhs 4f
    str r2, [r0], #4
    b 3b
4:
    bl main
    b Default_Handler
.size Reset_Handler, . - Reset_Handler

.section .text.Default_Handler, "ax", %progbits
.type Default_Handler, %function
.thumb_func
Default_Handler:
    cpsid i
    bl coretx_t12_fault
    b Default_Handler
.size Default_Handler, . - Default_Handler

.weak USART2_IRQHandler
.thumb_set USART2_IRQHandler, Default_Handler
.weak OTG_FS_IRQHandler
.thumb_set OTG_FS_IRQHandler, Default_Handler

.section .note.GNU-stack, "", %progbits
