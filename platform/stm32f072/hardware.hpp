// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/hardware.hpp"
#include "boards/i6s/hardware.hpp"
#include "boards/i6x/hardware.hpp"
#include "platform/stm32f072/radio/radio_gpio.hpp"

#include <type_traits>

namespace coretx::firmware::stm32f072 {

using Hardware = std::conditional_t<features::i6s, i6s::Hardware, i6x::Hardware>;
inline constexpr auto gimbal_inputs = Hardware::gimbal_inputs;
inline constexpr auto stock_inputs = Hardware::stock_inputs;
inline constexpr auto adc_inputs = Hardware::adc_inputs;
static_assert(stock_inputs.size() == stock_input_count);
static_assert(adc_inputs.size() == adc_input_count);
static_assert(Hardware::extra_analog.size() == extra_analog_count);
static_assert(Hardware::trim_buttons == board::trim_buttons);
static_assert(Hardware::external_module_active_high == external_module_active_high);
static_assert(features::t12 || Hardware::digital_inputs.size() == board::digital_inputs);
static_assert(features::t12 ||
              Hardware::external_module_digital_mask == board::external_module_digital_mask);
static_assert([] {
    for (std::size_t i{}; i < Hardware::digital_inputs.size() && !features::t12; ++i) {
        if ((Hardware::digital_inputs[i].released != DigitalInput::Released::analog) !=
            board::swd_input(i)) {
            return false;
        }
    }
    return true;
}());

inline constexpr auto i6x_radio_pins = i6x::Hardware::radio;
inline constexpr auto i6s_radio_pins = i6s::Hardware::radio;
inline constexpr auto external_module_power = Hardware::external_module_power;
inline constexpr auto external_module_gpio_clock = gpio_clock(external_module_power);

} // namespace coretx::firmware::stm32f072
