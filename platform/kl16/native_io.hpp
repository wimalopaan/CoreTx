// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/kl16/registers.hpp"

namespace coretx::kl16 {

struct NativeIo {
    [[nodiscard]] static std::uint32_t read32(const std::uintptr_t address) noexcept {
        return *reinterpret_cast<volatile std::uint32_t *>(address);
    }
    static void write32(const std::uintptr_t address, const std::uint32_t value) noexcept {
        *reinterpret_cast<volatile std::uint32_t *>(address) = value;
    }
    static void write_address(const std::uintptr_t address, const std::uintptr_t value) noexcept {
        write32(address, static_cast<std::uint32_t>(value));
    }
    [[nodiscard]] static std::uint8_t read8(const std::uintptr_t address) noexcept {
        return *reinterpret_cast<volatile std::uint8_t *>(address);
    }
    static void write8(const std::uintptr_t address, const std::uint8_t value) noexcept {
        *reinterpret_cast<volatile std::uint8_t *>(address) = value;
    }

    static void initialize_timebase() noexcept {
        write32(registers::systick, 0);
        write32(registers::systick + 4U, 0xFFFFFF);
        write32(registers::systick + 8U, 0);
        write32(registers::systick, 5); // CPU clock, polling only; no interrupt.
        previous_ticks_ = read32(registers::systick + 8U);
        micros_ = 0;
        remainder_ = 0;
    }

    // Poll at least once per 349 ms SysTick period at 48 MHz.
    [[nodiscard]] static std::uint32_t now_us() noexcept {
        const auto current = read32(registers::systick + 8U);
        const auto elapsed = ((previous_ticks_ - current) & 0xFFFFFFU) + remainder_;
        previous_ticks_ = current;
        micros_ += elapsed / 48U;
        remainder_ = elapsed % 48U;
        return micros_;
    }

    static void delay_us(const std::uint32_t delay) noexcept {
        const auto started = now_us();
        while ((now_us() - started) < delay) {
        }
    }

  private:
    inline static std::uint32_t previous_ticks_{};
    inline static std::uint32_t micros_{};
    inline static std::uint32_t remainder_{};
};

} // namespace coretx::kl16
