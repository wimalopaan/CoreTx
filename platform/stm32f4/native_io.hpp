// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f4/clock.hpp"

namespace coretx::stm32f4 {

struct NativeIo {
    static std::uint8_t read8(const std::uintptr_t address) noexcept {
        return *reinterpret_cast<volatile std::uint8_t*>(address);
    }
    static std::uint32_t read32(const std::uintptr_t address) noexcept {
        return *reinterpret_cast<volatile std::uint32_t*>(address);
    }
    static void write32(const std::uintptr_t address, const std::uint32_t value) noexcept {
        *reinterpret_cast<volatile std::uint32_t*>(address) = value;
    }
    static void write8(const std::uintptr_t address, const std::uint8_t value) noexcept {
        *reinterpret_cast<volatile std::uint8_t*>(address) = value;
    }
    static void dma_barrier() noexcept { __DMB(); }
    static void enable_irq(IRQn_Type irq) noexcept { NVIC_EnableIRQ(irq); }
    static void disable_irq(IRQn_Type irq) noexcept { NVIC_DisableIRQ(irq); }
    static void clear_pending_irq(IRQn_Type irq) noexcept { NVIC_ClearPendingIRQ(irq); }
    static void initialize_timebase() noexcept {
        SysTick->LOAD = SysTick_LOAD_RELOAD_Msk;
        SysTick->VAL = 0;
        SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
        previous_ = SysTick->VAL;
    }
    static std::uint32_t now_us() noexcept {
        const auto current = SysTick->VAL;
        const auto elapsed = (previous_ - current) & SysTick_VAL_CURRENT_Msk;
        previous_ = current;
        const auto ticks = elapsed + remainder_;
        constexpr auto ticks_per_us = core_clock_hz / 1'000'000U;
        micros_ += ticks / ticks_per_us;
        remainder_ = ticks % ticks_per_us;
        return micros_;
    }
    static void delay_us(const std::uint32_t delay) noexcept {
        const auto start = now_us();
        while (now_us() - start < delay) {}
    }

  private:
    inline static std::uint32_t previous_{}, micros_{}, remainder_{};
};

} // namespace coretx::stm32f4
