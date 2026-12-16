// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/driver_types.hpp"
#include "platform/stm32f4/clock.hpp"
#include "platform/stm32f4/gpio.hpp"
#include <algorithm>

namespace coretx::stm32f4 {

template <typename Io, Pin Output> struct DacTone {
    static_assert(Output.port == Port::a && Output.number == 4); // DAC channel 1

    static void initialize() noexcept {
        configure<Io>(Output, 3);
        constexpr auto clock = RCC_BASE + offsetof(RCC_TypeDef, APB1ENR);
        modify<Io>(clock, 0, RCC_APB1ENR_DACEN | RCC_APB1ENR_TIM6EN);
        (void)Io::read32(clock);
        stop();
        Io::write32(TIM6_BASE + offsetof(TIM_TypeDef, DIER), 0);
        Io::write32(TIM6_BASE + offsetof(TIM_TypeDef, PSC), 0);
        Io::write32(TIM6_BASE + offsetof(TIM_TypeDef, CR2), TIM_CR2_MMS_1);
    }

    static void play(const TimestampUs now, const std::uint32_t hz,
                     const DurationUs duration) noexcept {
        stop();
        if (hz == 0 || duration == DurationUs{}) {
            return;
        }
        // TIM6 triggers each step of the DAC's 0..127 triangle.
        constexpr auto wave_clock = apb1_timer_clock_hz / (2U * 127U);
        const auto period =
            std::clamp<std::uint32_t>((wave_clock + hz / 2U) / hz, 2U, 65'536U);
        Io::write32(TIM6_BASE + offsetof(TIM_TypeDef, ARR), period - 1U);
        Io::write32(TIM6_BASE + offsetof(TIM_TypeDef, EGR), TIM_EGR_UG);
        Io::write32(dac_data, center - 64U);
        Io::write32(dac_control, DAC_CR_EN1 | DAC_CR_TEN1 | DAC_CR_WAVE1_1 |
                                     DAC_CR_MAMP1_2 | DAC_CR_MAMP1_1);
        Io::write32(timer_control, TIM_CR1_CEN);
        started_ = now;
        duration_ = duration;
    }

    static void service(const TimestampUs now) noexcept {
        if (duration_ != DurationUs{} && (now - started_) >= duration_) {
            stop();
        }
    }

    static void stop() noexcept {
        Io::write32(timer_control, 0);
        Io::write32(dac_control, DAC_CR_EN1);
        Io::write32(dac_data, center);
        duration_ = {};
    }

  private:
    static constexpr auto timer_control = TIM6_BASE + offsetof(TIM_TypeDef, CR1);
    static constexpr auto dac_control = DAC_BASE + offsetof(DAC_TypeDef, CR);
    static constexpr auto dac_data = DAC_BASE + offsetof(DAC_TypeDef, DHR12R1);
    static constexpr std::uint32_t center = 2048U;
    inline static TimestampUs started_{};
    inline static DurationUs duration_{};
};

} // namespace coretx::stm32f4
