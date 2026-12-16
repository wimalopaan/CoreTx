// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f2/clock.hpp"

namespace coretx::stm32f2 {

struct NativeIo {
    [[nodiscard]] static std::uint8_t read8(const std::uintptr_t address) noexcept {
        return *reinterpret_cast<volatile std::uint8_t*>(address);
    }
    static void write8(const std::uintptr_t address, const std::uint8_t value) noexcept {
        *reinterpret_cast<volatile std::uint8_t*>(address) = value;
    }
    [[nodiscard]] static std::uint32_t read32(const std::uintptr_t address) noexcept {
        return *reinterpret_cast<volatile std::uint32_t *>(address);
    }
    static void write32(const std::uintptr_t address, const std::uint32_t value) noexcept {
        *reinterpret_cast<volatile std::uint32_t *>(address) = value;
    }
    static void dma_barrier() noexcept { __DMB(); }
    static void enable_irq(IRQn_Type irq) noexcept { NVIC_EnableIRQ(irq); }
    static void disable_irq(IRQn_Type irq) noexcept { NVIC_DisableIRQ(irq); }
    static void clear_pending_irq(IRQn_Type irq) noexcept { NVIC_ClearPendingIRQ(irq); }

    static void initialize_timebase() noexcept {
        constexpr auto control = SysTick_BASE + offsetof(SysTick_Type, CTRL);
        write32(control, 0);
        write32(SysTick_BASE + offsetof(SysTick_Type, LOAD), SysTick_LOAD_RELOAD_Msk);
        write32(systick_value, 0);
        write32(control, SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk);
        previous_ticks_ = read32(systick_value);
        micros_ = remainder_ = 0;
    }

    // At 120 MHz, the 24-bit counter wraps approximately every 140 ms.
    [[nodiscard]] static std::uint32_t now_us() noexcept {
        const auto current = read32(systick_value);
        const auto elapsed = ((previous_ticks_ - current) & tick_mask) + remainder_;
        previous_ticks_ = current;
        constexpr auto ticks_per_us = stm32::core_clock_hz / 1'000'000U;
        micros_ += elapsed / ticks_per_us;
        remainder_ = elapsed % ticks_per_us;
        return micros_;
    }
    static void delay_us(const std::uint32_t delay) noexcept {
        const auto started = now_us();
        while ((now_us() - started) < delay) {
        }
    }

  private:
    inline static constexpr auto systick_value = SysTick_BASE + offsetof(SysTick_Type, VAL);
    inline static constexpr std::uint32_t tick_mask = SysTick_VAL_CURRENT_Msk;
    inline static std::uint32_t previous_ticks_{};
    inline static std::uint32_t micros_{};
    inline static std::uint32_t remainder_{};
};

} // namespace coretx::stm32f2
