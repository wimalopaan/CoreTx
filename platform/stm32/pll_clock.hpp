// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

namespace coretx::stm32 {

inline constexpr std::uint32_t core_clock_hz = 120'000'000U;
inline constexpr auto apb1_clock_hz = core_clock_hz / 4U;
inline constexpr auto apb2_clock_hz = core_clock_hz / 2U;
inline constexpr auto apb1_timer_clock_hz = apb1_clock_hz * 2U;

template <typename Io, std::uint32_t CrystalMHz, typename VoltageReady>
[[nodiscard]] bool initialize_pll_clock(VoltageReady voltage_ready) noexcept {
    const auto wait_for = [](const std::uintptr_t address, const std::uint32_t mask,
                             const std::uint32_t expected) {
        for (unsigned attempt{}; attempt < 100'000U; ++attempt) {
            if ((Io::read32(address) & mask) == expected) {
                return true;
            }
        }
        return false;
    };
    const auto update = [](const std::uintptr_t address, const std::uint32_t mask,
                           const std::uint32_t value) {
        Io::write32(address, (Io::read32(address) & ~mask) | value);
    };
    constexpr auto cr = RCC_BASE + offsetof(RCC_TypeDef, CR);
    constexpr auto cfgr = RCC_BASE + offsetof(RCC_TypeDef, CFGR);
    constexpr auto flash = FLASH_R_BASE + offsetof(FLASH_TypeDef, ACR);
    if (!wait_for(cr, RCC_CR_PLLRDY, 0)) {
        return false;
    }
    update(cr, 0, RCC_CR_HSEON);
    if (!wait_for(cr, RCC_CR_HSERDY, RCC_CR_HSERDY)) {
        return false;
    }
    update(flash, FLASH_ACR_LATENCY,
           FLASH_ACR_LATENCY_3WS | FLASH_ACR_PRFTEN | FLASH_ACR_ICEN | FLASH_ACR_DCEN);
    if (!wait_for(flash, FLASH_ACR_LATENCY, FLASH_ACR_LATENCY_3WS)) {
        return false;
    }
    // 1 MHz PLL input, 240 MHz VCO, 120 MHz SYSCLK and 48 MHz USB.
    Io::write32(RCC_BASE + offsetof(RCC_TypeDef, PLLCFGR),
                (CrystalMHz << RCC_PLLCFGR_PLLM_Pos) | (240U << RCC_PLLCFGR_PLLN_Pos) |
                    RCC_PLLCFGR_PLLSRC_HSE | (5U << RCC_PLLCFGR_PLLQ_Pos));
    update(cfgr, RCC_CFGR_PPRE1 | RCC_CFGR_PPRE2, RCC_CFGR_PPRE1_DIV4 | RCC_CFGR_PPRE2_DIV2);
    update(cr, 0, RCC_CR_PLLON);
    if (!wait_for(cr, RCC_CR_PLLRDY, RCC_CR_PLLRDY) || !voltage_ready()) {
        return false;
    }
    update(cfgr, RCC_CFGR_SW, RCC_CFGR_SW_PLL);
    return wait_for(cfgr, RCC_CFGR_SWS, RCC_CFGR_SWS_PLL);
}

} // namespace coretx::stm32
