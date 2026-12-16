// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/driver_types.hpp"
#include "platform/stm32f4/adc.hpp"
#include <array>

namespace coretx::stm32f4 {

template <typename Io, const auto& Inputs> class AdcDma {
    using Adc = ADC_TypeDef;
    using Stream = DMA_Stream_TypeDef;
    using Error = firmware::AdcError;
    using Event = firmware::ScanEvent;

    struct Group {
        std::uintptr_t adc, stream, status, clear;
        std::uint32_t channel, complete, errors, half;
    };
    static constexpr std::array groups{
        Group{ADC1_BASE, DMA2_Stream4_BASE, DMA2_BASE + offsetof(DMA_TypeDef, HISR),
              DMA2_BASE + offsetof(DMA_TypeDef, HIFCR), 0, DMA_HISR_TCIF4,
              DMA_HISR_TEIF4 | DMA_HISR_DMEIF4 | DMA_HISR_FEIF4, DMA_HISR_HTIF4},
        Group{ADC3_BASE, DMA2_Stream0_BASE, DMA2_BASE + offsetof(DMA_TypeDef, LISR),
              DMA2_BASE + offsetof(DMA_TypeDef, LIFCR), DMA_SxCR_CHSEL_1, DMA_LISR_TCIF0,
              DMA_LISR_TEIF0 | DMA_LISR_DMEIF0 | DMA_LISR_FEIF0, DMA_LISR_HTIF0}};
    static constexpr auto counts = [] {
        std::array<std::uint32_t, groups.size()> result{};
        for (const auto& entry : Inputs) {
            ++result[entry.input.adc3];
        }
        return result;
    }();
    static_assert(counts[0] > 0 && counts[0] <= 16 && counts[1] > 0 && counts[1] <= 16);

  public:
    static Error initialize() noexcept {
        constexpr auto apb2 = RCC_BASE + offsetof(RCC_TypeDef, APB2ENR);
        constexpr auto ahb1 = RCC_BASE + offsetof(RCC_TypeDef, AHB1ENR);
        modify<Io>(apb2, 0, RCC_APB2ENR_ADC1EN | RCC_APB2ENR_ADC3EN);
        modify<Io>(ahb1, 0, RCC_AHB1ENR_DMA2EN);
        (void)Io::read32(apb2);
        (void)Io::read32(ahb1);
        // Keep X9E sample-and-hold timing close to the previous 8 MHz ADC clock.
        Io::write32(ADC123_COMMON_BASE + offsetof(ADC_Common_TypeDef, CCR), ADC_CCR_ADCPRE);
        active_ = sampled_ = false;
        for (const auto& g : groups) {
            Io::write32(g.adc + offsetof(Adc, CR1), ADC_CR1_SCAN);
            Io::write32(g.adc + offsetof(Adc, CR2), ADC_CR2_ADON);
            Io::write32(g.adc + offsetof(Adc, SQR1), 0);
            Io::write32(g.adc + offsetof(Adc, SQR2), 0);
            Io::write32(g.adc + offsetof(Adc, SQR3), 0);
        }
        std::array<unsigned, groups.size()> ranks{};
        for (const auto& entry : Inputs) {
            const auto& input = entry.input;
            configure<Io>(input.pin, 3);
            const auto adc = groups[input.adc3].adc;
            const auto channel = input.channel;
            const auto sample_reg = channel < 10 ? offsetof(Adc, SMPR2) : offsetof(Adc, SMPR1);
            const auto shift = (channel < 10 ? channel : channel - 10U) * 3U;
            modify<Io>(adc + sample_reg, 7U << shift, (input.adc3 ? 3U : 2U) << shift);
            const auto rank = ranks[input.adc3]++;
            const auto addr = rank < 6 ? offsetof(Adc, SQR3) :
                              rank < 12 ? offsetof(Adc, SQR2) : offsetof(Adc, SQR1);
            modify<Io>(adc + addr, 0, std::uint32_t{channel} << ((rank % 6U) * 5U));
        }
        for (std::size_t i = 0; i < groups.size(); ++i) {
            modify<Io>(groups[i].adc + offsetof(Adc, SQR1), ADC_SQR1_L,
                       (counts[i] - 1U) << ADC_SQR1_L_Pos);
        }
        Io::delay_us(10);
        return error_ = Error::none;
    }

    static Event service(const TimestampUs now, auto& samples) noexcept {
        if (!active_) {
            if (sampled_ && now - started_ < DurationUs{5'000}) {
                return Event::pending;
            }
            started_ = now;
            sampled_ = true;
            if (!start()) {
                return fail(Error::sequence);
            }
            active_ = true;
            return Event::pending;
        }
        bool complete = true;
        for (const auto& g : groups) {
            const auto flags = Io::read32(g.status);
            if ((flags & g.errors) != 0 ||
                (Io::read32(g.adc + offsetof(Adc, SR)) & ADC_SR_OVR) != 0) {
                return fail(Error::sequence);
            }
            complete = complete && (flags & g.complete) != 0;
        }
        if (!complete) {
            return now - started_ >= DurationUs{2'000} ? fail(Error::timeout) : Event::pending;
        }
        Io::dma_barrier();
        std::array<std::size_t, groups.size()> offsets{};
        for (const auto& entry : Inputs) {
            const auto bank = entry.input.adc3;
            const auto raw = buffers_[bank][offsets[bank]++];
            samples[entry.slot] = static_cast<std::uint16_t>(entry.input.inverted ? 4095U - raw : raw);
        }
        active_ = false;
        error_ = Error::none;
        return Event::complete;
    }

    static Error error() noexcept { return error_; }
    static TimestampUs sampled_at() noexcept { return started_; }

  private:
    static bool start() noexcept {
        for (std::size_t i = 0; i < groups.size(); ++i) {
            const auto& g = groups[i];
            if (!wait_for<Io>(g.stream + offsetof(Stream, CR), DMA_SxCR_EN, 0)) {
                return false;
            }
            Io::write32(g.adc + offsetof(Adc, CR2), ADC_CR2_ADON);
            Io::write32(g.adc + offsetof(Adc, SR), 0);
            Io::write32(g.clear, g.complete | g.errors | g.half);
            Io::write32(g.stream + offsetof(Stream, FCR), 0);
            Io::write32(g.stream + offsetof(Stream, PAR), g.adc + offsetof(Adc, DR));
            Io::write32(g.stream + offsetof(Stream, M0AR),
                        reinterpret_cast<std::uintptr_t>(buffers_[i]));
            Io::write32(g.stream + offsetof(Stream, NDTR), counts[i]);
            Io::write32(g.stream + offsetof(Stream, CR), g.channel | DMA_SxCR_MINC |
                            DMA_SxCR_MSIZE_0 | DMA_SxCR_PSIZE_0 | DMA_SxCR_EN);
        }
        for (const auto& g : groups) {
            Io::write32(g.adc + offsetof(Adc, CR2), ADC_CR2_ADON | ADC_CR2_DMA | ADC_CR2_SWSTART);
        }
        return true;
    }

    static Event fail(const Error error) noexcept {
        for (const auto& g : groups) {
            Io::write32(g.adc + offsetof(Adc, CR2), 0);
            Io::write32(g.stream + offsetof(Stream, CR), 0);
            Io::write32(g.adc + offsetof(Adc, CR2), ADC_CR2_ADON);
        }
        Io::delay_us(10);
        active_ = false;
        error_ = error;
        return Event::failed;
    }

    inline static volatile std::uint16_t buffers_[groups.size()][Inputs.size()]{};
    inline static bool active_{}, sampled_{};
    inline static TimestampUs started_{};
    inline static Error error_{Error::none};
};

} // namespace coretx::stm32f4
