// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/interrupt_vectors.h"

#include <MKL16Z4.h>

#include <cstddef>
#include <cstdint>

namespace coretx::kl16 {

namespace registers {
inline constexpr std::uintptr_t sopt2 = SIM_BASE + offsetof(SIM_Type, SOPT2);
inline constexpr std::uintptr_t sopt5 = SIM_BASE + offsetof(SIM_Type, SOPT5);
inline constexpr std::uintptr_t scgc4 = SIM_BASE + offsetof(SIM_Type, SCGC4);
inline constexpr std::uintptr_t scgc5 = SIM_BASE + offsetof(SIM_Type, SCGC5);
inline constexpr std::uintptr_t scgc6 = SIM_BASE + offsetof(SIM_Type, SCGC6);
inline constexpr std::uintptr_t scgc7 = SIM_BASE + offsetof(SIM_Type, SCGC7);
inline constexpr std::uintptr_t clkdiv1 = SIM_BASE + offsetof(SIM_Type, CLKDIV1);
inline constexpr std::uintptr_t uid_low = SIM_BASE + offsetof(SIM_Type, UIDL);
inline constexpr std::uintptr_t copc = SIM_BASE + offsetof(SIM_Type, COPC);
inline constexpr std::uintptr_t mcg = MCG_BASE;
inline constexpr std::uintptr_t adc = ADC0_BASE;
inline constexpr std::uintptr_t spi0 = SPI0_BASE;
inline constexpr std::uintptr_t systick = SysTick_BASE;
inline constexpr std::uintptr_t vtor = SCB_BASE + offsetof(SCB_Type, VTOR);
inline constexpr std::uintptr_t nvic_enable = NVIC_BASE + offsetof(NVIC_Type, ISER);
inline constexpr std::uintptr_t nvic_disable = NVIC_BASE + offsetof(NVIC_Type, ICER);
inline constexpr std::uintptr_t nvic_clear = NVIC_BASE + offsetof(NVIC_Type, ICPR);
inline constexpr auto gpio_set = offsetof(GPIO_Type, PSOR);
inline constexpr auto gpio_clear = offsetof(GPIO_Type, PCOR);
inline constexpr auto gpio_input = offsetof(GPIO_Type, PDIR);
inline constexpr auto gpio_direction = offsetof(GPIO_Type, PDDR);
static_assert(CORETX_SYSTICK_CTRL == systick + offsetof(SysTick_Type, CTRL));
static_assert(CORETX_SCB_VTOR == vtor);
static_assert(CORETX_NVIC_ICER == nvic_disable && CORETX_NVIC_ICPR == nvic_clear);
static_assert(CORETX_CORE_VECTORS == 15 - SysTick_IRQn);
static_assert(CORETX_KL16_DMA0_IRQ == DMA0_IRQn && CORETX_KL16_DMA2_IRQ == DMA2_IRQn);
static_assert(CORETX_KL16_LAST_IRQ == PORTC_PORTD_IRQn);
} // namespace registers

} // namespace coretx::kl16
