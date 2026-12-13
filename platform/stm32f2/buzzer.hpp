// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/utility/time.hpp"
#include "platform/stm32f2/gpio.hpp"

#include <array>

namespace coretx::stm32f2 {

// TIM6 clocks DAC1 channel 1; DMA1 stream 5 alternates two samples around midscale.
template <typename Io, Pin Output, Pin Mute> struct DacBuzzer {
    static void initialize() noexcept {
        drive<Io>(Mute, true);
        mode<Io>(Output, GPIO_MODER_MODER0_Msk);
        modify<Io>(gpio(Output) + registers::gpio_pupdr, GPIO_PUPDR_PUPD0 << (Output.number * 2U), 0);
        modify<Io>(registers::rcc_ahb1enr, 0, RCC_AHB1ENR_DMA1EN);
        static_cast<void>(Io::read32(registers::rcc_ahb1enr));
        modify<Io>(registers::rcc_apb1enr, 0, RCC_APB1ENR_DACEN | RCC_APB1ENR_TIM6EN);
        static_cast<void>(Io::read32(registers::rcc_apb1enr));
        stop();
        Io::write32(TIM6_BASE + offsetof(TIM_TypeDef, CR2), TIM_CR2_MMS_1); // Update event on TRGO.
        Io::write32(TIM6_BASE + offsetof(TIM_TypeDef, PSC), 15U); // 16 MHz HSI / 16.
        Io::write32(stream + offsetof(DMA_Stream_TypeDef, NDTR), static_cast<std::uint32_t>(samples.size()));
        Io::write32(stream + offsetof(DMA_Stream_TypeDef, PAR), dac_data);
        Io::write32(stream + offsetof(DMA_Stream_TypeDef, M0AR),
                    static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(samples.data())));
        constexpr auto dac_dma_channel = 7U;
        Io::write32(stream + offsetof(DMA_Stream_TypeDef, CR),
                    (dac_dma_channel << DMA_SxCR_CHSEL_Pos) | DMA_SxCR_MSIZE_0 |
                    DMA_SxCR_PSIZE_0 | DMA_SxCR_MINC | DMA_SxCR_CIRC | DMA_SxCR_DIR_0 | DMA_SxCR_EN);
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
        Io::write32(TIM6_BASE + offsetof(TIM_TypeDef, EGR), TIM_EGR_UG);
        Io::write32(DAC_BASE + offsetof(DAC_TypeDef, SR), DAC_SR_DMAUDR1);
        Io::write32(dac_control, DAC_CR_DMAEN1 | DAC_CR_TEN1 | DAC_CR_EN1);
        Io::write32(timer_control, TIM_CR1_CEN);
        started_ = now;
        duration_ = duration;
    }

    static void service(const TimestampUs now) noexcept {
        if (duration_.count() != 0 && (now - started_) >= duration_) {
            stop();
        }
    }

    static void stop() noexcept {
        Io::write32(timer_control, 0);
        Io::write32(dac_control, DAC_CR_EN1);
        Io::write32(dac_data, midpoint);
        duration_ = {};
    }

  private:
    static constexpr auto timer_control = TIM6_BASE + offsetof(TIM_TypeDef, CR1);
    static constexpr auto dac_control = DAC_BASE + offsetof(DAC_TypeDef, CR);
    static constexpr auto dac_data = DAC_BASE + offsetof(DAC_TypeDef, DHR12R1);
    static constexpr auto stream = DMA1_Stream5_BASE;
    static constexpr std::uint32_t timer_hz = 1'000'000U;
    static constexpr std::uint16_t midpoint = 2048;
    inline static constexpr std::array<std::uint16_t, 2> samples{midpoint - 128, midpoint + 128};
    inline static TimestampUs started_{};
    inline static DurationUs duration_{};
};

} // namespace coretx::stm32f2
