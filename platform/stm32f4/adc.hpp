// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f4/gpio.hpp"

#include <initializer_list>

namespace coretx::stm32f4 {

struct Analog {
    Pin pin;
    std::uint8_t channel;
    bool inverted{};
    bool adc3{};
};

template <typename Io> struct Adc {
    static void initialize(const auto& inputs) noexcept {
        constexpr auto clock = RCC_BASE + offsetof(RCC_TypeDef, APB2ENR);
        modify<Io>(clock, 0, RCC_APB2ENR_ADC1EN | RCC_APB2ENR_ADC3EN);
        (void)Io::read32(clock);
        Io::write32(ADC123_COMMON_BASE + offsetof(ADC_Common_TypeDef, CCR), ADC_CCR_ADCPRE);
        for (const auto& input : inputs) {
            configure<Io>(input.pin, 3);
        }
        for (const auto adc : {ADC1_BASE, ADC3_BASE}) {
            Io::write32(adc + offsetof(ADC_TypeDef, CR1), 0);
            Io::write32(adc + offsetof(ADC_TypeDef, SQR1), 0);
            Io::write32(adc + offsetof(ADC_TypeDef, CR2), ADC_CR2_ADON);
        }
        Io::delay_us(10);
    }

    [[nodiscard]] static bool sample(const Analog input, std::uint16_t& result) noexcept {
        const auto adc = input.adc3 ? ADC3_BASE : ADC1_BASE;
        const auto channel = input.channel;
        const auto sampling = adc +
            (channel < 10 ? offsetof(ADC_TypeDef, SMPR2) : offsetof(ADC_TypeDef, SMPR1));
        const auto shift = (channel < 10 ? channel : channel - 10U) * 3U;
        modify<Io>(sampling, 7U << shift, (input.adc3 ? 3U : 2U) << shift);
        Io::write32(adc + offsetof(ADC_TypeDef, SQR3), channel);
        const auto status = adc + offsetof(ADC_TypeDef, SR);
        Io::write32(status, 0);
        Io::write32(adc + offsetof(ADC_TypeDef, CR2), ADC_CR2_ADON | ADC_CR2_SWSTART);
        if (!wait_for<Io>(status, ADC_SR_EOC, ADC_SR_EOC)) {
            return false;
        }
        const auto value = Io::read32(adc + offsetof(ADC_TypeDef, DR));
        if (value > 4095) {
            return false;
        }
        result = static_cast<std::uint16_t>(input.inverted ? 4095U - value : value);
        return true;
    }
};

} // namespace coretx::stm32f4
