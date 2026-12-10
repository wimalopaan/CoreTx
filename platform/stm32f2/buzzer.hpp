// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/utility/time.hpp"
#include "platform/stm32f2/registers.hpp"

#include <array>

namespace coretx::stm32f2 {

// TIM6 clocks DAC1 channel 1; DMA1 stream 5 alternates two samples around midscale.
template <typename Io, Pin Output, Pin Mute> struct DacBuzzer {
    static void initialize() noexcept {
        drive<Io>(Mute, true);
        mode<Io>(Output, 3);
        modify<Io>(gpio(Output) + 0xCU, 3U << (Output.number * 2U), 0);
        modify<Io>(registers::rcc + 0x30U, 0, 1U << 21);
        static_cast<void>(Io::read32(registers::rcc + 0x30U));
        modify<Io>(registers::rcc + 0x40U, 0, (1U << 29) | (1U << 4));
        static_cast<void>(Io::read32(registers::rcc + 0x40U));
        stop();
        Io::write32(tim6 + 4U, 2U << 4U); // Update event on TRGO.
        Io::write32(tim6 + 0x28U, 15U);   // 16 MHz HSI / 16.
        Io::write32(stream + 4U, static_cast<std::uint32_t>(samples.size()));
        Io::write32(stream + 8U, dac_data);
        Io::write32(stream + 12U,
                    static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(samples.data())));
        Io::write32(stream, (7U << 25U) | (1U << 13U) | (1U << 11U) | (1U << 10U) | (1U << 8U) |
                                (1U << 6U) | 1U);
        Io::delay_us(20);
        drive<Io>(Mute, false);
    }

    static void play(const TimestampUs now, const std::uint32_t hz,
                     const DurationUs duration) noexcept {
        if (hz == 0 || hz > timer_hz / 4U || duration.count() == 0) {
            stop();
            return;
        }
        stop();
        Io::write32(tim6 + 0x2CU, timer_hz / (2U * hz) - 1U);
        Io::write32(tim6 + 0x14U, 1U); // Load the prescaler before enabling DAC triggers.
        Io::write32(dac + 0x34U, 1U << 13U);
        Io::write32(dac, (1U << 12U) | (1U << 2U) | 1U);
        Io::write32(tim6, 1U);
        started_ = now;
        duration_ = duration;
    }

    static void service(const TimestampUs now) noexcept {
        if (duration_.count() != 0 && (now - started_) >= duration_) {
            stop();
        }
    }

    static void stop() noexcept {
        Io::write32(tim6, 0);
        Io::write32(dac, 1U);
        Io::write32(dac_data, midpoint);
        duration_ = {};
    }

  private:
    static constexpr std::uintptr_t tim6 = 0x40001000, dac = 0x40007400;
    static constexpr std::uintptr_t dac_data = dac + 8U, stream = 0x40026088;
    static constexpr std::uint32_t timer_hz = 1'000'000U;
    static constexpr std::uint16_t midpoint = 2048;
    inline static constexpr std::array<std::uint16_t, 2> samples{midpoint - 128, midpoint + 128};
    inline static TimestampUs started_{};
    inline static DurationUs duration_{};
};

} // namespace coretx::stm32f2
