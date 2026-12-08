// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/utility/time.hpp"
#include "platform/stm32f072/peripherals.hpp"

#include <cstddef>
#include <cstdint>

namespace coretx::firmware {
using literals::operator""_us;
using literals::operator""_ms;
} // namespace coretx::firmware

namespace coretx::firmware::stm32f072 {

inline constexpr std::uint32_t cpu_hz = 48'000'000;
inline constexpr std::uint32_t timer_hz = 1'000'000;
inline constexpr std::uint32_t ready_timeout = 100'000;

enum class HardwareError : std::uint8_t {
    none,
    hsi_ready,
    hsi_switch,
    oscillators_off,
    hse_ready,
    flash_latency,
    pll_ready,
    pll_switch,
    timer_stopped,
    stack_guard,
    watchdog,
    bootloader
};

template <typename Io>
[[nodiscard]] constexpr bool wait_for(const std::uintptr_t address, const std::uint32_t mask,
                                      const std::uint32_t expected,
                                      const std::uint32_t attempts) noexcept {
    for (std::uint32_t i = 0; i < attempts; ++i) {
        if ((Io::read(address) & mask) == expected) {
            return true;
        }
    }
    return false;
}

template <typename Io>
[[nodiscard]] constexpr HardwareError
initialize(const std::uint32_t attempts = ready_timeout) noexcept {
    Io::write(Rcc::cr, Io::read(Rcc::cr) | RCC_CR_HSION);
    if (!wait_for<Io>(Rcc::cr, RCC_CR_HSIRDY, RCC_CR_HSIRDY, attempts)) {
        return HardwareError::hsi_ready;
    }
    Io::write(Rcc::cfgr, (Io::read(Rcc::cfgr) & ~std::uint32_t{RCC_CFGR_SW}) | RCC_CFGR_SW_HSI);
    if (!wait_for<Io>(Rcc::cfgr, RCC_CFGR_SWS, RCC_CFGR_SWS_HSI, attempts)) {
        return HardwareError::hsi_switch;
    }
    Io::write(Rcc::cr,
              Io::read(Rcc::cr) & ~std::uint32_t{RCC_CR_PLLON | RCC_CR_HSEON | RCC_CR_CSSON});
    if (!wait_for<Io>(Rcc::cr, RCC_CR_PLLRDY | RCC_CR_HSERDY, 0, attempts)) {
        return HardwareError::oscillators_off;
    }
    Io::write(Rcc::cr, (Io::read(Rcc::cr) & ~std::uint32_t{RCC_CR_HSEBYP}) | RCC_CR_HSEON);
    if (!wait_for<Io>(Rcc::cr, RCC_CR_HSERDY, RCC_CR_HSERDY, attempts)) {
        return HardwareError::hse_ready;
    }
    Io::write(Flash::acr, FLASH_ACR_LATENCY | FLASH_ACR_PRFTBE);
    if ((Io::read(Flash::acr) & FLASH_ACR_LATENCY) == 0) {
        return HardwareError::flash_latency;
    }
    Io::write(Rcc::cfgr2,
              (Io::read(Rcc::cfgr2) & ~std::uint32_t{RCC_CFGR2_PREDIV}) | RCC_CFGR2_PREDIV_DIV1);
    // Both reference boards use 8 MHz HSE / 1 * 6, with undivided AHB/APB.
    Io::write(Rcc::cfgr, (Io::read(Rcc::cfgr) &
                          ~std::uint32_t{RCC_CFGR_PLLSRC | RCC_CFGR_PLLXTPRE | RCC_CFGR_PLLMUL |
                                         RCC_CFGR_HPRE | RCC_CFGR_PPRE | RCC_CFGR_SW}) |
                             RCC_CFGR_PLLSRC_HSE_PREDIV | RCC_CFGR_PLLXTPRE_HSE_PREDIV_DIV1 |
                             RCC_CFGR_PLLMUL6 | RCC_CFGR_HPRE_DIV1 | RCC_CFGR_PPRE_DIV1);
    Io::write(Rcc::cr, Io::read(Rcc::cr) | RCC_CR_PLLON);
    if (!wait_for<Io>(Rcc::cr, RCC_CR_PLLRDY, RCC_CR_PLLRDY, attempts)) {
        return HardwareError::pll_ready;
    }
    Io::write(Rcc::cfgr, (Io::read(Rcc::cfgr) & ~std::uint32_t{RCC_CFGR_SW}) | RCC_CFGR_SW_PLL);
    if (!wait_for<Io>(Rcc::cfgr, RCC_CFGR_SWS, RCC_CFGR_SWS_PLL, attempts)) {
        return HardwareError::pll_switch;
    }
    return HardwareError::none;
}

} // namespace coretx::firmware::stm32f072
