/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

/* Assembly equivalents; checked against the CMSIS declarations in registers.hpp. */
#define CORETX_SYSTICK_CTRL 0xE000E010
#define CORETX_SCB_VTOR 0xE000ED08
#define CORETX_NVIC_ICER 0xE000E180
#define CORETX_NVIC_ICPR 0xE000E280
#define CORETX_CORE_VECTORS 16

#define CORETX_KL16_DMA0_IRQ 0
#define CORETX_KL16_DMA2_IRQ 2
#define CORETX_KL16_LAST_IRQ 31

#define CORETX_F205_USART2_IRQ 38
#define CORETX_F205_OTG_FS_IRQ 67
#define CORETX_F205_LAST_IRQ 80
