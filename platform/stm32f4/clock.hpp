// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f4/registers.hpp"
#include "platform/stm32/pll_clock.hpp"

namespace coretx::stm32f4 {

using stm32::core_clock_hz;
using stm32::apb1_clock_hz;
using stm32::apb2_clock_hz;
using stm32::apb1_timer_clock_hz;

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
    modify<Io>(cfgr, RCC_CFGR_HPRE | RCC_CFGR_PPRE1 | RCC_CFGR_PPRE2, 0);
    modify<Io>(cr, RCC_CR_PLLON, 0);
    constexpr auto ahb_reset = RCC_BASE + offsetof(RCC_TypeDef, AHB1RSTR);
    constexpr auto apb1_reset = RCC_BASE + offsetof(RCC_TypeDef, APB1RSTR);
    constexpr auto apb2_reset = RCC_BASE + offsetof(RCC_TypeDef, APB2RSTR);
    Io::write32(ahb_reset, RCC_AHB1RSTR_DMA1RST | RCC_AHB1RSTR_DMA2RST);
    Io::write32(ahb_reset, 0);
    Io::write32(apb1_reset, RCC_APB1RSTR_SPI3RST);
    Io::write32(apb1_reset, 0);
    Io::write32(apb2_reset, RCC_APB2RSTR_ADCRST);
    Io::write32(apb2_reset, 0);
    return true;
}

template <typename Io, std::uint32_t CrystalMHz>
[[nodiscard]] bool initialize_clock() noexcept {
    constexpr auto apb1 = RCC_BASE + offsetof(RCC_TypeDef, APB1ENR);
    if (!initialize_hsi<Io>()) {
        return false;
    }
    modify<Io>(apb1, 0, RCC_APB1ENR_PWREN);
    (void)Io::read32(apb1);
    modify<Io>(PWR_BASE + offsetof(PWR_TypeDef, CR), 0, PWR_CR_VOS);
    return stm32::initialize_pll_clock<Io, CrystalMHz>([] {
        return wait_for<Io>(PWR_BASE + offsetof(PWR_TypeDef, CSR), PWR_CSR_VOSRDY, PWR_CSR_VOSRDY);
    });
}

} // namespace coretx::stm32f4
