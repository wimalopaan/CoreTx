/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "platform/interrupt_vectors.h"

.syntax unified
.cpu cortex-m3
.thumb

.section .isr_vector, "a", %progbits
.global vector_table
vector_table:
    .word __stack_top
    .word Reset_Handler
    .rept CORETX_CORE_VECTORS + CORETX_F205_DMA1_STREAM5_IRQ - 2
    .word Default_Handler
    .endr
    .word DMA1_Stream5_IRQHandler
    .rept CORETX_F205_DMA1_STREAM6_IRQ - CORETX_F205_DMA1_STREAM5_IRQ - 1
    .word Default_Handler
    .endr
    .word DMA1_Stream6_IRQHandler
    .rept CORETX_F205_USART2_IRQ - CORETX_F205_DMA1_STREAM6_IRQ - 1
    .word Default_Handler
    .endr
    .word USART2_IRQHandler
    .rept CORETX_F205_TIM6_DAC_IRQ - CORETX_F205_USART2_IRQ - 1
    .word Default_Handler
    .endr
    .word TIM6_DAC_IRQHandler
    .rept CORETX_F205_OTG_FS_IRQ - CORETX_F205_TIM6_DAC_IRQ - 1
    .word Default_Handler
    .endr
    .word OTG_FS_IRQHandler
    .rept CORETX_F205_LAST_IRQ - CORETX_F205_OTG_FS_IRQ
    .word Default_Handler
    .endr

#ifdef CORETX_EDGETX_MODEL
.section .edgetx_compat, "a", %progbits
    .ascii "edgetx-"
    .ascii CORETX_EDGETX_MODEL
    .asciz "-CoreTX"
#endif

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
    ldr r1, =CORETX_SYSTICK_CTRL
    str r0, [r1]
    ldr r1, =CORETX_SCB_VTOR
    ldr r2, =vector_table
    str r2, [r1]
    ldr r1, =CORETX_NVIC_ICER
    ldr r2, =CORETX_NVIC_ICPR
    mvns r3, r0
    .rept (CORETX_F205_LAST_IRQ / 32) + 1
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
.weak DMA1_Stream5_IRQHandler
.thumb_set DMA1_Stream5_IRQHandler, Default_Handler
.weak DMA1_Stream6_IRQHandler
.thumb_set DMA1_Stream6_IRQHandler, Default_Handler
.weak OTG_FS_IRQHandler
.thumb_set OTG_FS_IRQHandler, Default_Handler
.weak TIM6_DAC_IRQHandler
.thumb_set TIM6_DAC_IRQHandler, Default_Handler

.section .note.GNU-stack, "", %progbits
