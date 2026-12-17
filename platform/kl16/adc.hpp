// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/kl16/gpio.hpp"

#include <array>

namespace coretx::kl16 {

template <typename Io, const auto& Inputs> struct Adc {
    using Samples = std::array<std::uint16_t, Inputs.size()>;

    [[nodiscard]] static bool initialize() noexcept {
        using namespace registers;
        Io::write32(scgc6, Io::read32(scgc6) | SIM_SCGC6_ADC0_MASK);
        for (const auto analog : Inputs)
            Io::write32(pcr(analog.pin), 0);
        Io::write32(adc_sc1, ADC_SC1_ADCH_MASK); // Disable the conversion channel.
        constexpr auto adc_mode = ADC_CFG1_MODE(1) | ADC_CFG1_ADLSMP_MASK | ADC_CFG1_ADIV(1);
        Io::write32(adc + offsetof(ADC_Type, CFG1), adc_mode | ADC_CFG1_ADICLK(3));
        Io::write32(adc_cfg2, ADC_CFG2_ADLSTS(1) | ADC_CFG2_ADACKEN_MASK | ADC_CFG2_MUXSEL_MASK);
        Io::write32(adc + offsetof(ADC_Type, SC2), 0);
        constexpr auto average_32 = ADC_SC3_AVGE_MASK | ADC_SC3_AVGS(3);
        Io::write32(adc_sc3, ADC_SC3_CALF_MASK | average_32);
        Io::write32(adc_sc3, ADC_SC3_CAL_MASK | average_32);
        if (!adc_status(adc_sc3, ADC_SC3_CAL_MASK, 0) || (Io::read32(adc_sc3) & ADC_SC3_CALF_MASK))
            return false;
        constexpr auto plus = offsetof(ADC_Type, CLPS), minus = offsetof(ADC_Type, CLMS);
        constexpr auto stride = sizeof(ADC_Type::CLPS);
        constexpr auto calibration_size = offsetof(ADC_Type, CLP0) - plus + stride;
        static_assert(offsetof(ADC_Type, CLM0) - minus + stride == calibration_size);
        constexpr auto gain_msb = (ADC_PG_PG_MASK + 1U) / 2U;
        for (const auto base : {plus, minus}) {
            std::uint32_t sum{};
            for (std::size_t offset = 0; offset < calibration_size; offset += stride)
                sum += Io::read32(adc + base + offset);
            Io::write32(adc + (base == plus ? offsetof(ADC_Type, PG) : offsetof(ADC_Type, MG)),
                        (sum / 2U) | gain_msb);
        }
        Io::write32(adc + offsetof(ADC_Type, CFG1), adc_mode); // 24 MHz bus clock / 2.
        Io::write32(adc_sc3, ADC_SC3_AVGE_MASK | ADC_SC3_AVGS(1));
        return true;
    }

    [[nodiscard]] static bool sample(Samples& samples) noexcept {
        using namespace registers;
        for (std::size_t i = 0; i < Inputs.size(); ++i) {
            // Use the longest sample time with high-speed conversions on either mux bank.
            Io::write32(adc_cfg2, Inputs[i].bank_b ? ADC_CFG2_ADHSC_MASK | ADC_CFG2_MUXSEL_MASK
                                                 : ADC_CFG2_ADHSC_MASK);
            Io::write32(adc_sc1, Inputs[i].channel);
            if (!adc_status(adc_sc1, ADC_SC1_COCO_MASK, ADC_SC1_COCO_MASK))
                return false;
            const auto value = Io::read32(adc + offsetof(ADC_Type, R[0]));
            if (value > 4095)
                return false;
            samples[i] = static_cast<std::uint16_t>(value);
        }
        Io::write32(adc_cfg2, ADC_CFG2_ADHSC_MASK | ADC_CFG2_MUXSEL_MASK);
        return true;
    }

  private:
    static constexpr auto adc_sc1 = ADC0_BASE + offsetof(ADC_Type, SC1[0]);
    static constexpr auto adc_cfg2 = ADC0_BASE + offsetof(ADC_Type, CFG2);
    static constexpr auto adc_sc3 = ADC0_BASE + offsetof(ADC_Type, SC3);

    // Share the bounded polling loop between calibration and sampling.
    [[nodiscard, gnu::noinline, gnu::noclone]]
    static bool adc_status(const std::uintptr_t address, const std::uint32_t mask,
                           const std::uint32_t expected) noexcept {
        const auto started = Io::now_us();
        for (std::uint32_t attempt = 0; attempt < 1'000'000; ++attempt) {
            if ((Io::read32(address) & mask) == expected)
                return true;
            if ((Io::now_us() - started) >= 100'000)
                return false;
        }
        return false;
    }
};

} // namespace coretx::kl16
