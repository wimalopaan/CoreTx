// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f2/registers.hpp"

namespace coretx::stm32f2 {

template <typename Io, typename Pins> struct Spi2SdBus {
    static void initialize() noexcept {
        input<Io>(Pins::detect);
        output<Io>(Pins::select, true);
        for (const auto pin : Pins::spi) {
            modify<Io>(gpio(pin) + 4U, 1U << pin.number, 0);
            modify<Io>(gpio(pin) + 8U, 3U << (pin.number * 2U), 2U << (pin.number * 2U));
            modify<Io>(gpio(pin) + 0xCU, 3U << (pin.number * 2U), 1U << (pin.number * 2U));
            const auto shift = (pin.number % 8U) * 4U;
            const auto af = gpio(pin) + (pin.number < 8 ? 0x20U : 0x24U);
            modify<Io>(af, 15U << shift, 5U << shift);
            mode<Io>(pin, 2);
        }
        modify<Io>(registers::rcc + 0x40U, 0, 1U << 14);
        static_cast<void>(Io::read32(registers::rcc + 0x40U));
        speed(5); // 16 MHz / 64 for card initialization.
    }
    static void fast() noexcept { speed(2); } // 2 MHz data transfers.
    static void select(const bool selected) noexcept { drive<Io>(Pins::select, !selected); }
    [[nodiscard]] static bool present() noexcept { return !level<Io>(Pins::detect); }
    [[nodiscard]] static std::uint32_t now_us() noexcept { return Io::now_us(); }

    static bool exchange(const std::uint8_t byte, std::uint8_t& answer) noexcept {
        if (!wait(2)) {
            return false;
        }
        Io::write8(spi + 12U, byte);
        if (!wait(1)) {
            return false;
        }
        answer = Io::read8(spi + 12U);
        return true;
    }

  private:
    inline static constexpr auto spi = registers::spi2;

    static void speed(const unsigned divider) noexcept {
        Io::write32(spi, 0);
        Io::write32(spi, (1U << 9) | (1U << 8) | (1U << 6) | (divider << 3) | (1U << 2));
    }
    [[nodiscard]] static bool wait(const std::uint32_t mask) noexcept {
        const auto start = now_us();
        do {
            if (Io::read32(spi + 8U) & mask) {
                return true;
            }
        } while (now_us() - start < 2'000U);
        return false;
    }
};

} // namespace coretx::stm32f2
