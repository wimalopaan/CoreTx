// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f4/registers.hpp"

namespace coretx::stm32f4 {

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

} // namespace coretx::stm32f4
