/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "platform/sender_vectors.h"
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
#if CORETX_X9E && CORETX_CRSF && !defined(CORETX_X9E_CONVERTER)
    .rept 2 /* Reserved core vectors 14 and 15. */
    .word Default_Handler
    .endr
    .rept 12 /* IRQ 0 through 11. */
    .word Default_Handler
    .endr
#if CORETX_MULTI_CRSF
    .word DMA1_Stream1_IRQHandler /* IRQ 12 */
#else
    .word Default_Handler
#endif
    .word Default_Handler /* IRQ 13 */
#if CORETX_MULTI_CRSF
    .word DMA1_Stream3_IRQHandler /* IRQ 14 */
#else
    .word Default_Handler
#endif
    .word Default_Handler /* IRQ 15 */
    .word DMA1_Stream5_IRQHandler
    .word DMA1_Stream6_IRQHandler
    .rept 20 /* IRQ 18 through 37. */
    .word Default_Handler
    .endr
    .word USART2_IRQHandler
#if CORETX_MULTI_CRSF
    .word USART3_IRQHandler /* IRQ 39 */
#else
    .word Default_Handler
#endif
    .rept 17 /* IRQ 40 through 56. */
    .word Default_Handler
    .endr
#if CORETX_MULTI_CRSF
    .word DMA2_Stream1_IRQHandler /* IRQ 57 */
#else
    .word Default_Handler
#endif
    .rept 11 /* IRQ 58 through 68. */
    .word Default_Handler
    .endr
#if CORETX_MULTI_CRSF
    .word DMA2_Stream6_IRQHandler /* IRQ 69 */
#else
    .word Default_Handler
#endif
    .word Default_Handler /* IRQ 70 */
#if CORETX_MULTI_CRSF
    .word USART6_IRQHandler /* IRQ 71 */
#else
    .word Default_Handler
#endif
    .rept 10 /* IRQ 72 through 81. */
    .word Default_Handler
    .endr
#else
    .rept 84 /* PendSV, SysTick, and IRQ 0 through 81. */
    .word Default_Handler
    .endr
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
    bl main
    b Default_Handler
.size Reset_Handler, . - Reset_Handler

.section .text.Default_Handler, "ax", %progbits
.type Default_Handler, %function
.thumb_func
Default_Handler:
    cpsid i
    bl coretx_stm32f4_fault
    b Default_Handler
.size Default_Handler, . - Default_Handler
.section .note.GNU-stack, "", %progbits
