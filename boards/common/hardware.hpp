// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/core/input_setup.hpp"

namespace coretx::firmware {

inline constexpr std::size_t stock_input_count = 10;
inline constexpr std::size_t battery_index = stock_input_count;
inline constexpr std::size_t extra_analog_count = features::i6s ? 5 : 4;
inline constexpr std::size_t extra_adc_count = features::x9e ? 4
    : features::extended_inputs ? extra_analog_count : 0;
inline constexpr std::size_t sender_input_count = stock_input_count + 1 + extra_adc_count;
inline constexpr bool external_module_active_high = features::i6s;

[[nodiscard]] constexpr std::int32_t battery_millivolts(const std::uint16_t raw) noexcept {
    // OpenI6X nominal stock scaling, translated from half-resolution ADC to mV.
    return static_cast<std::int32_t>((std::uint32_t{raw} * 1000U + 210U) / 421U + 200U);
}

namespace board {
inline constexpr std::size_t digital_inputs = !features::t12 && features::i6s ? 5 : 2;
static_assert(digital_inputs <= digital_input_count);
inline constexpr bool trim_buttons = !features::i6s;
inline constexpr std::uint8_t external_module_digital_mask =
    !features::t12 && features::i6s ? (1U << 2) | (1U << 3) : 0;
// Digital inputs on the SWD pins; enabling them disconnects a debugger.
inline constexpr std::uint8_t swd_digital_mask = !features::t12 && features::i6s ? 0b11 : 0;
[[nodiscard]] constexpr bool external_module_input(const std::size_t index) noexcept {
    return ((external_module_digital_mask >> index) & 1U) != 0;
}
[[nodiscard]] constexpr bool swd_input(const std::size_t index) noexcept {
    return ((swd_digital_mask >> index) & 1U) != 0;
}
} // namespace board

} // namespace coretx::firmware
