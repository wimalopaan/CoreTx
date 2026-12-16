// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f2/clock.hpp"

#include "coretx/utility/time.hpp"
#include "platform/stm32f2/gpio.hpp"

namespace coretx::stm32f2 {

template <typename Io, Pin Output, Pin Mute> struct DacBuzzer {
    static void initialize() noexcept {
        drive<Io>(Mute, true);
        mode<Io>(Output, GPIO_MODER_MODER0_Msk);
        modify<Io>(gpio(Output) + registers::gpio_pupdr, GPIO_PUPDR_PUPD0 << (Output.number * 2U), 0);
        modify<Io>(registers::rcc_apb1enr, 0, RCC_APB1ENR_DACEN | RCC_APB1ENR_TIM6EN);
        static_cast<void>(Io::read32(registers::rcc_apb1enr));
        stop();
        Io::write32(TIM6_BASE + offsetof(TIM_TypeDef, PSC),
                    stm32::apb1_timer_clock_hz / timer_hz - 1U);
        Io::enable_irq(TIM6_DAC_IRQn);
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
        Io::write32(TIM6_BASE + offsetof(TIM_TypeDef, ARR), timer_hz / (2U * hz) - 1U);
        Io::write32(timer_control, TIM_CR1_URS); // Loading PSC/ARR must not trigger an IRQ.
        Io::write32(TIM6_BASE + offsetof(TIM_TypeDef, EGR), TIM_EGR_UG);
        Io::write32(timer_status, 0);
        Io::clear_pending_irq(TIM6_DAC_IRQn);
        high_ = false;
        Io::write32(timer_interrupts, TIM_DIER_UIE);
        Io::write32(timer_control, TIM_CR1_URS | TIM_CR1_CEN);
        started_ = now;
        duration_ = duration;
    }

    static void service(const TimestampUs now) noexcept {
        if (duration_.count() != 0 && (now - started_) >= duration_) {
            stop();
        }
    }

    static void stop() noexcept {
        Io::write32(timer_interrupts, 0);
        Io::write32(timer_control, 0);
        Io::write32(timer_status, 0);
        Io::clear_pending_irq(TIM6_DAC_IRQn);
        Io::write32(dac_control, DAC_CR_EN1);
        Io::write32(dac_data, midpoint);
        duration_ = {};
    }

    static void interrupt() noexcept {
        if ((Io::read32(timer_status) & TIM_SR_UIF) != 0 &&
            (Io::read32(timer_interrupts) & TIM_DIER_UIE) != 0) {
            Io::write32(timer_status, 0);
            Io::write32(dac_data, high_ ? midpoint + 128 : midpoint - 128);
            high_ = !high_;
        }
    }

  private:
    static constexpr auto timer_control = TIM6_BASE + offsetof(TIM_TypeDef, CR1);
    static constexpr auto timer_interrupts = TIM6_BASE + offsetof(TIM_TypeDef, DIER);
    static constexpr auto timer_status = TIM6_BASE + offsetof(TIM_TypeDef, SR);
    static constexpr auto dac_control = DAC_BASE + offsetof(DAC_TypeDef, CR);
    static constexpr auto dac_data = DAC_BASE + offsetof(DAC_TypeDef, DHR12R1);
    static constexpr std::uint32_t timer_hz = 1'000'000U;
    static constexpr std::uint16_t midpoint = 2048;
    inline static volatile bool high_{};
    inline static TimestampUs started_{};
    inline static DurationUs duration_{};
};

} // namespace coretx::stm32f2
