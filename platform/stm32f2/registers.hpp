// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/interrupt_vectors.h"

#include <stm32f205xx.h>

#include <cstddef>
#include <cstdint>

namespace coretx::stm32f2 {

namespace registers {
inline constexpr std::uintptr_t rcc = RCC_BASE;
inline constexpr std::uintptr_t adc1 = ADC1_BASE;
inline constexpr std::uintptr_t adc_common = ADC123_COMMON_BASE;
inline constexpr std::uintptr_t usart2 = USART2_BASE;
inline constexpr std::uintptr_t systick = SysTick_BASE;
inline constexpr auto rcc_ahb1enr = rcc + offsetof(RCC_TypeDef, AHB1ENR);
inline constexpr auto rcc_apb1enr = rcc + offsetof(RCC_TypeDef, APB1ENR);
inline constexpr auto rcc_apb2enr = rcc + offsetof(RCC_TypeDef, APB2ENR);
inline constexpr auto gpio_otyper = offsetof(GPIO_TypeDef, OTYPER);
inline constexpr auto gpio_ospeedr = offsetof(GPIO_TypeDef, OSPEEDR);
inline constexpr auto gpio_pupdr = offsetof(GPIO_TypeDef, PUPDR);
inline constexpr auto gpio_afrl = offsetof(GPIO_TypeDef, AFR);
inline constexpr auto gpio_afrh = gpio_afrl + sizeof(GPIO_TypeDef::AFR[0]);
static_assert(CORETX_SYSTICK_CTRL == systick + offsetof(SysTick_Type, CTRL));
static_assert(CORETX_SCB_VTOR == SCB_BASE + offsetof(SCB_Type, VTOR));
static_assert(CORETX_NVIC_ICER == NVIC_BASE + offsetof(NVIC_Type, ICER));
static_assert(CORETX_NVIC_ICPR == NVIC_BASE + offsetof(NVIC_Type, ICPR));
static_assert(CORETX_CORE_VECTORS == 15 - SysTick_IRQn);
static_assert(CORETX_F205_USART2_IRQ == USART2_IRQn && CORETX_F205_OTG_FS_IRQ == OTG_FS_IRQn);
static_assert(CORETX_F205_DMA1_STREAM5_IRQ == DMA1_Stream5_IRQn &&
              CORETX_F205_DMA1_STREAM6_IRQ == DMA1_Stream6_IRQn);
static_assert(CORETX_F205_TIM6_DAC_IRQ == TIM6_DAC_IRQn);
static_assert(CORETX_F205_LAST_IRQ == RNG_IRQn);
} // namespace registers

template <typename Io>
void modify(const std::uintptr_t address, const std::uint32_t mask,
            const std::uint32_t value) noexcept {
    Io::write32(address, (Io::read32(address) & ~mask) | value);
}

} // namespace coretx::stm32f2
