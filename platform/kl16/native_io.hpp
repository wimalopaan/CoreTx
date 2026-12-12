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

    [[nodiscard]] static bool initialize_timebase() noexcept {
        write32(registers::scgc6, read32(registers::scgc6) | (1U << 23));
        write32(registers::pit, 1); // Run normally, freeze while halted.
        write32(pit0 + 8U, 0);
        write32(pit1 + 8U, 0);
        write32(pit0, 23); // Divide the 24 MHz bus clock down to 1 MHz.
        write32(pit1, 0xFFFFFFFFU);
        write32(pit1 + 8U, 5); // Enable channel 1, chained to channel 0.
        write32(pit0 + 8U, 1);
        for (unsigned attempt{}; attempt < 256; ++attempt) {
            if (read32(pit1 + 4U) != 0)
                return true;
        }
        return false;
    }

    [[nodiscard]] static std::uint32_t now_us() noexcept {
        return ~read32(pit1 + 4U);
    }

    static void delay_us(const std::uint32_t delay) noexcept {
        const auto started = now_us();
        while (now_us() - started <= delay) {
        }
    }

  private:
    static constexpr auto pit0 = registers::pit + 0x100U;
    static constexpr auto pit1 = pit0 + 0x10U;
};

} // namespace coretx::kl16
