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
        write32(registers::scgc6, read32(registers::scgc6) | SIM_SCGC6_PIT_MASK);
        write32(PIT_BASE + offsetof(PIT_Type, MCR), PIT_MCR_FRZ_MASK);
        write32(PIT_BASE + offsetof(PIT_Type, CHANNEL[0].TCTRL), 0);
        write32(PIT_BASE + offsetof(PIT_Type, CHANNEL[1].TCTRL), 0);
        write32(PIT_BASE + offsetof(PIT_Type, CHANNEL[0].LDVAL), 23); // 24 MHz bus / 24.
        write32(PIT_BASE + offsetof(PIT_Type, CHANNEL[1].LDVAL), PIT_LDVAL_TSV_MASK);
        write32(PIT_BASE + offsetof(PIT_Type, CHANNEL[1].TCTRL), PIT_TCTRL_CHN_MASK | PIT_TCTRL_TEN_MASK);
        write32(PIT_BASE + offsetof(PIT_Type, CHANNEL[0].TCTRL), PIT_TCTRL_TEN_MASK);
        for (unsigned attempt{}; attempt < 256; ++attempt) {
            if (read32(pit1_value) != 0)
                return true;
        }
        return false;
    }

    [[nodiscard]] static std::uint32_t now_us() noexcept {
        return ~read32(pit1_value);
    }

    static void delay_us(const std::uint32_t delay) noexcept {
        const auto started = now_us();
        while (now_us() - started <= delay) {
        }
    }

  private:
    static constexpr auto pit1_value = PIT_BASE + offsetof(PIT_Type, CHANNEL[1].CVAL);
};

} // namespace coretx::kl16
