// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f2/registers.hpp"
#include "platform/stm32/pll_clock.hpp"

namespace coretx::stm32f2 {

template <typename Io>
[[nodiscard]] bool wait_for(std::uintptr_t address, std::uint32_t mask,
                            std::uint32_t expected) noexcept {
    for (std::uint32_t attempt = 0; attempt < 100'000; ++attempt) {
        if ((Io::read32(address) & mask) == expected) {
            return true;
        }
    }
    return false;
}

template <typename Io> [[nodiscard]] bool initialize_hsi() noexcept {
    constexpr auto cr = RCC_BASE + offsetof(RCC_TypeDef, CR);
    constexpr auto cfgr = RCC_BASE + offsetof(RCC_TypeDef, CFGR);
    modify<Io>(cr, 0, RCC_CR_HSION);
    if (!wait_for<Io>(cr, RCC_CR_HSIRDY, RCC_CR_HSIRDY)) {
        return false;
    }
    modify<Io>(cfgr, RCC_CFGR_SW, RCC_CFGR_SW_HSI);
    if (!wait_for<Io>(cfgr, RCC_CFGR_SWS, RCC_CFGR_SWS_HSI)) {
        return false;
    }
    // Only lower prescalers after switching away from the bootloader's PLL.
    modify<Io>(cfgr, RCC_CFGR_HPRE | RCC_CFGR_PPRE1 | RCC_CFGR_PPRE2, 0);
    modify<Io>(cr, RCC_CR_PLLON, 0);
    return true;
}

template <typename Io> void reset_peripherals() noexcept {
    constexpr auto ahb1rstr = RCC_BASE + offsetof(RCC_TypeDef, AHB1RSTR);
    constexpr auto apb1rstr = RCC_BASE + offsetof(RCC_TypeDef, APB1RSTR);
    constexpr auto apb2rstr = RCC_BASE + offsetof(RCC_TypeDef, APB2RSTR);
    // Preserve GPIO and the power latch while stopping inherited bus activity.
    Io::write32(ahb1rstr, RCC_AHB1RSTR_DMA1RST | RCC_AHB1RSTR_DMA2RST);
    Io::write32(ahb1rstr, 0);
    constexpr auto apb1_reset = RCC_APB1RSTR_TIM2RST | RCC_APB1RSTR_TIM3RST |
        RCC_APB1RSTR_TIM4RST | RCC_APB1RSTR_TIM5RST | RCC_APB1RSTR_TIM6RST |
        RCC_APB1RSTR_TIM7RST | RCC_APB1RSTR_TIM12RST | RCC_APB1RSTR_TIM13RST |
        RCC_APB1RSTR_TIM14RST | RCC_APB1RSTR_SPI2RST | RCC_APB1RSTR_SPI3RST |
        RCC_APB1RSTR_USART2RST | RCC_APB1RSTR_USART3RST | RCC_APB1RSTR_UART4RST |
        RCC_APB1RSTR_UART5RST | RCC_APB1RSTR_I2C1RST | RCC_APB1RSTR_I2C2RST |
        RCC_APB1RSTR_I2C3RST | RCC_APB1RSTR_DACRST;
    constexpr auto apb2_reset = RCC_APB2RSTR_TIM1RST | RCC_APB2RSTR_TIM8RST |
        RCC_APB2RSTR_USART1RST | RCC_APB2RSTR_USART6RST | RCC_APB2RSTR_ADCRST |
        RCC_APB2RSTR_SDIORST | RCC_APB2RSTR_SPI1RST | RCC_APB2RSTR_TIM9RST |
        RCC_APB2RSTR_TIM10RST | RCC_APB2RSTR_TIM11RST;
    Io::write32(apb1rstr, apb1_reset);
    Io::write32(apb2rstr, apb2_reset);
    Io::write32(apb1rstr, 0);
    Io::write32(apb2rstr, 0);
    Io::write32(registers::rcc_apb1enr, 0);
    Io::write32(registers::rcc_apb2enr, 0);
}

} // namespace coretx::stm32f2
