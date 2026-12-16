// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/driver_types.hpp"
#include "platform/stm32f072/registers.hpp"

namespace coretx::firmware::stm32f072 {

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

inline constexpr std::uint32_t cpu_hz = 48'000'000;
inline constexpr std::uint32_t timer_hz = 1'000'000;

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

namespace coretx::firmware {

template <typename Io, unsigned Timer = 2> class Clock {
    using Peripheral = stm32f072::TimerRegisters<TIM2_BASE>;

    // TIM2's 32-bit counter is the timestamp ABI, shared by Mmio and the radio IRQ.
    static_assert(Timer == 2, "The system clock requires the 32-bit TIM2 counter");

  public:
    Clock() = delete;
    [[nodiscard]] static constexpr stm32f072::HardwareError
    initialize(const std::uint32_t attempts = stm32f072::ready_timeout) noexcept {
        using namespace stm32f072;
        Io::write(stm32f072::Systick::ctrl, 0);
        Io::write(stm32f072::Scb::icsr, SCB_ICSR_PENDSTCLR_Msk);
        if (const auto error = stm32f072::initialize<Io>(attempts); error != HardwareError::none) {
            return error;
        }
        return initialize_timer(cpu_hz, attempts);
    }
    [[nodiscard]] static constexpr stm32f072::HardwareError
    initialize_timer(const std::uint32_t source_hz,
                     const std::uint32_t attempts = stm32f072::ready_timeout) noexcept {
        using namespace stm32f072;
        Io::write(stm32f072::Rcc::apb1enr, Io::read(stm32f072::Rcc::apb1enr) | RCC_APB1ENR_TIM2EN);
        (void)Io::read(stm32f072::Rcc::apb1enr);
        Io::write(stm32f072::Rcc::apb1rstr,
                  Io::read(stm32f072::Rcc::apb1rstr) | RCC_APB1RSTR_TIM2RST);
        Io::write(stm32f072::Rcc::apb1rstr,
                  Io::read(stm32f072::Rcc::apb1rstr) & ~std::uint32_t{RCC_APB1RSTR_TIM2RST});
        Io::write(stm32f072::Rcc::apb2enr,
                  Io::read(stm32f072::Rcc::apb2enr) | RCC_APB2ENR_DBGMCUEN);
        (void)Io::read(stm32f072::Rcc::apb2enr);
        Io::write(stm32f072::DbgMcu::apb1fz,
                  Io::read(stm32f072::DbgMcu::apb1fz) | DBGMCU_APB1_FZ_DBG_TIM2_STOP);
        Io::write(Peripheral::cr1, 0);
        Io::write(Peripheral::dier, 0);
        Io::write(Peripheral::psc, source_hz / timer_hz - 1U);
        Io::write(Peripheral::arr, TIM_ARR_ARR);
        Io::write(Peripheral::egr, TIM_EGR_UG);
        Io::write(Peripheral::sr, 0);
        Io::write(Peripheral::cnt, 0);
        Io::write(Peripheral::cr1, TIM_CR1_CEN);
        const auto first = sample();
        for (std::uint32_t i{0}; i < attempts; ++i) {
            if (sample() != first) {
                return HardwareError::none;
            }
        }
        return HardwareError::timer_stopped;
    }
    // Keep the single register read inline, including measurement builds with -Os.
    [[nodiscard, gnu::always_inline]] static constexpr TimestampUs sample() noexcept {
        return TimestampUs{Io::read(Peripheral::cnt)};
    }
};

} // namespace coretx::firmware
