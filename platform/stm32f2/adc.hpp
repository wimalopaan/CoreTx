// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f2/clock.hpp"

namespace coretx::stm32f2 {

template <typename Io> struct Adc {
    static void initialize(const auto& inputs) noexcept {
        using namespace registers;
        modify<Io>(rcc + 0x44U, 0, 1U << 8);
        static_cast<void>(Io::read32(rcc + 0x44U));
        for (const auto input : inputs) {
            mode<Io>(input.pin, 3);
            modify<Io>(gpio(input.pin) + 0xCU, 3U << (input.pin.number * 2U), 0);
        }
        Io::write32(adc_common + 4U, 0); // PCLK2 / 2 = 8 MHz.
        Io::write32(adc1 + 4U, 0);
        Io::write32(adc1 + 8U, 1);    // ADON, single 12-bit conversion.
        Io::write32(adc1 + 0x2CU, 0); // One conversion per sequence.
        Io::delay_us(10);
    }

    [[nodiscard]] static bool sample(const std::uint8_t channel, std::uint16_t& result) noexcept {
        using registers::adc1;
        const auto sample_register = adc1 + (channel < 10 ? 0x10U : 0xCU);
        const auto shift = (channel < 10 ? channel : channel - 10U) * 3U;
        modify<Io>(sample_register, 7U << shift, 2U << shift); // 28 ADC cycles.
        Io::write32(adc1 + 0x34U, channel);
        Io::write32(adc1, 0);
        Io::write32(adc1 + 8U, 1U | (1U << 30));
        if (!wait_for<Io>(adc1, 2, 2)) {
            return false;
        }
        const auto value = Io::read32(adc1 + 0x4CU);
        if (value > 4095) {
            return false;
        }
        result = static_cast<std::uint16_t>(value);
        return true;
    }
};

} // namespace coretx::stm32f2
