// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f2/clock.hpp"
#include "platform/stm32f2/gpio.hpp"

namespace coretx::stm32f2 {

template <typename Io> struct Adc {
    static void initialize(const auto& inputs) noexcept {
        using namespace registers;
        modify<Io>(rcc_apb2enr, 0, RCC_APB2ENR_ADC1EN);
        static_cast<void>(Io::read32(rcc_apb2enr));
        for (const auto input : inputs) {
            mode<Io>(input.pin, GPIO_MODER_MODER0_Msk);
            modify<Io>(gpio(input.pin) + gpio_pupdr, GPIO_PUPDR_PUPD0 << (input.pin.number * 2U), 0);
        }
        Io::write32(adc_common + offsetof(ADC_Common_TypeDef, CCR), ADC_CCR_ADCPRE); // 60 MHz / 8.
        Io::write32(adc1 + offsetof(ADC_TypeDef, CR1), 0);
        Io::write32(adc1 + offsetof(ADC_TypeDef, CR2), ADC_CR2_ADON);
        Io::write32(adc1 + offsetof(ADC_TypeDef, SQR1), 0); // One conversion per sequence.
        Io::delay_us(10);
    }

    [[nodiscard]] static bool sample(const std::uint8_t channel, std::uint16_t& result) noexcept {
        using registers::adc1;
        const auto sample_register = adc1 +
            (channel < 10 ? offsetof(ADC_TypeDef, SMPR2) : offsetof(ADC_TypeDef, SMPR1));
        const auto shift = (channel < 10 ? channel : channel - 10U) * 3U;
        modify<Io>(sample_register, static_cast<std::uint32_t>(ADC_SMPR2_SMP0) << shift,
                   static_cast<std::uint32_t>(ADC_SMPR2_SMP0_1) << shift); // 28 ADC cycles.
        Io::write32(adc1 + offsetof(ADC_TypeDef, SQR3), channel);
        constexpr auto status = adc1 + offsetof(ADC_TypeDef, SR);
        Io::write32(status, 0);
        Io::write32(adc1 + offsetof(ADC_TypeDef, CR2), ADC_CR2_ADON | ADC_CR2_SWSTART);
        if (!wait_for<Io>(status, ADC_SR_EOC, ADC_SR_EOC)) {
            return false;
        }
        const auto value = Io::read32(adc1 + offsetof(ADC_TypeDef, DR));
        if (value > 4095) {
            return false;
        }
        result = static_cast<std::uint16_t>(value);
        return true;
    }
};

} // namespace coretx::stm32f2
