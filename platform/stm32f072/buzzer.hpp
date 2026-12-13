// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/driver_types.hpp"
#include "platform/stm32f072/clock.hpp"
#include "platform/stm32f072/gpio.hpp"
#include "platform/stm32f072/registers.hpp"

namespace coretx::firmware {

template <typename Io, unsigned Timer, Pin Output>
    requires stm32f072::TimerChannel1<Timer, Output>
class Buzzer {
    using Peripheral = stm32f072::TimerTraits<Timer>;

  public:
    Buzzer() = delete;

    static void initialize(const std::uint32_t source_hz = stm32f072::cpu_hz) noexcept {
        Io::write(stm32f072::Rcc::ahbenr, Io::read(stm32f072::Rcc::ahbenr) | gpio_clock(Output));
        Io::write(Peripheral::enable_register,
                  Io::read(Peripheral::enable_register) | Peripheral::enable_mask);
        (void)Io::read(Peripheral::enable_register);
        configure_alternate<Io>(Output, Peripheral::alternate(Output), false);
        Io::write(Peripheral::cr1, 0);
        Io::write(Peripheral::dier, 0);
        Io::write(Peripheral::psc, source_hz / timer_hz - 1U);
        Io::write(Peripheral::ccmr1, TIM_CCMR1_OC1M_1 | TIM_CCMR1_OC1M_2 | TIM_CCMR1_OC1PE);
        Io::write(Peripheral::ccer, TIM_CCER_CC1P);
        if constexpr (Peripheral::main_output) {
            Io::write(Peripheral::bdtr, TIM_BDTR_MOE);
        }
        until_ = {};
        active_ = false;
    }
    static void click(const TimestampUs now, const ClickTone tone = ClickTone::control) noexcept {
        play(now, tone == ClickTone::multiswitch ? multiswitch_hz : click_hz, click_duration);
    }
    static void play(const TimestampUs now, const std::uint32_t hz,
                     const DurationUs duration) noexcept {
        const auto period = timer_hz / hz;
        Io::write(Peripheral::arr, period - 1U);
        Io::write(Peripheral::ccr1, period / 2U);
        Io::write(Peripheral::cnt, 0);
        Io::write(Peripheral::egr, TIM_EGR_UG);
        Io::write(Peripheral::ccer, TIM_CCER_CC1E | TIM_CCER_CC1P);
        Io::write(Peripheral::cr1, TIM_CR1_ARPE | TIM_CR1_CEN);
        until_ = now + duration;
        active_ = true;
    }
    static void service(const TimestampUs now) noexcept {
        if (active_ && ((now - until_) < DurationUs{0x8000'0000U})) {
            stop();
        }
    }
    static void stop() noexcept {
        Io::write(Peripheral::ccer, TIM_CCER_CC1P);
        Io::write(Peripheral::cr1, 0);
        active_ = false;
    }

  private:
    static constexpr std::uint32_t timer_hz = 1'000'000U;
    static constexpr std::uint32_t click_hz = 2'200U;
    static constexpr std::uint32_t multiswitch_hz = 1'100U;
    static constexpr auto click_duration = 10'000_us;

    inline static TimestampUs until_{};
    inline static bool active_{};
};

} // namespace coretx::firmware
