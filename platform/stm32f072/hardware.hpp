// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/input_profile.hpp"
#include "boards/i6s/hardware.hpp"
#include "boards/i6x/hardware.hpp"
#include "platform/stm32f072/radio/radio_gpio.hpp"

#include <type_traits>

namespace coretx::firmware::stm32f072 {

using Hardware = std::conditional_t<features::i6s, i6s::Hardware, i6x::Hardware>;
inline constexpr auto gimbal_inputs = Hardware::gimbal_inputs;
inline constexpr auto stock_inputs = Hardware::stock_inputs;
inline constexpr auto adc_inputs = Hardware::adc_inputs;
inline constexpr auto hardware_input_profile =
    features::i6s ? input_profiles::i6s : input_profiles::i6x;
static_assert(stock_inputs.size() == stock_input_count);
static_assert(adc_inputs.size() == battery_index + 1 + hardware_input_profile.extra_adc_count());
static_assert(Hardware::extra_analog.size() == hardware_input_profile.optional_analogs);
static_assert(Hardware::digital_inputs.size() == hardware_input_profile.digital_slots);
static_assert([] {
    for (std::size_t i{}; i < Hardware::digital_inputs.size(); ++i) {
        if ((Hardware::digital_inputs[i].released != DigitalInput::Released::analog) !=
            hardware_input_profile.swd_input(i)) {
            return false;
        }
    }
    return true;
}());

[[nodiscard]] constexpr std::int32_t battery_millivolts(const std::uint16_t raw) noexcept {
    // OpenI6X nominal stock scaling, translated from half-resolution ADC to mV.
    return static_cast<std::int32_t>((std::uint32_t{raw} * 1000U + 210U) / 421U + 200U);
}

inline constexpr auto i6x_radio_pins = i6x::Hardware::radio;
inline constexpr auto i6s_radio_pins = i6s::Hardware::radio;
inline constexpr auto external_module_power = Hardware::external_module_power;
inline constexpr auto external_module_gpio_clock = gpio_clock(external_module_power);

} // namespace coretx::firmware::stm32f072
