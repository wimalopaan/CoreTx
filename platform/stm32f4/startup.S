/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "platform/interrupt_vectors.h"
.syntax unified
.cpu cortex-m4
.thumb

.section .isr_vector, "a", %progbits
.global vector_table
vector_table:
    .word __stack_top
    .word Reset_Handler
    .rept 5
    .word Default_Handler
    .endr
    .rept 4
    .word 0
    .endr
    .word Default_Handler /* SVCall */
    .word Default_Handler /* DebugMonitor */
    .word 0
    .rept 2 /* PendSV and SysTick */
    .word Default_Handler
    .endr
    .rept 12 /* IRQ 0 through 11. */
    .word Default_Handler
    .endr
    .word DMA1_Stream1_IRQHandler /* IRQ 12 */
    .word Default_Handler /* IRQ 13 */
    .word DMA1_Stream3_IRQHandler /* IRQ 14 */
    .word Default_Handler /* IRQ 15 */
    .word DMA1_Stream5_IRQHandler
    .word DMA1_Stream6_IRQHandler
    .rept 19 /* IRQ 18 through 36. */
    .word Default_Handler
    .endr
    .word USART1_IRQHandler /* IRQ 37 */
    .word USART2_IRQHandler
    .word USART3_IRQHandler /* IRQ 39 */
    .rept 17 /* IRQ 40 through 56. */
    .word Default_Handler
    .endr
    .word DMA2_Stream1_IRQHandler /* IRQ 57 */
    .word DMA2_Stream2_IRQHandler /* IRQ 58 */
    .rept 8 /* IRQ 59 through 66. */
    .word Default_Handler
    .endr
    .word OTG_FS_IRQHandler /* IRQ 67 */
    .word Default_Handler /* IRQ 68 */
    .word DMA2_Stream6_IRQHandler /* IRQ 69 */
    .word DMA2_Stream7_IRQHandler /* IRQ 70 */
    .word USART6_IRQHandler /* IRQ 71 */
    .rept 10 /* IRQ 72 through 81. */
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
    ldr r0, =__ccm_bss_start
    ldr r1, =__ccm_bss_end
    cmp r0, r1
    bhs 6f
    ldr r3, =CORETX_F407_RCC_AHB1ENR
    ldr r2, [r3]
    orr r2, r2, #CORETX_F407_CCMDATARAMEN
    str r2, [r3]
    ldr r2, [r3]
    movs r2, #0
5:
    str r2, [r0], #4
    cmp r0, r1
    blo 5b
6:
    bl main
    b Default_Handler
.size Reset_Handler, . - Reset_Handler

.section .text.Default_Handler, "ax", %progbits
.global Default_Handler
.type Default_Handler, %function
.thumb_func
Default_Handler:
    cpsid i
    bl coretx_stm32f4_fault
    b Default_Handler
.size Default_Handler, . - Default_Handler

.irp handler, DMA1_Stream1, DMA1_Stream3, DMA1_Stream5, DMA1_Stream6, USART1, USART2, USART3, DMA2_Stream1, DMA2_Stream2, OTG_FS, DMA2_Stream6, DMA2_Stream7, USART6
    .weak \handler\()_IRQHandler
    .thumb_set \handler\()_IRQHandler, Default_Handler
.endr

.section .note.GNU-stack, "", %progbits
