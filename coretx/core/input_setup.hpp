// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/core/controls.hpp"
#include "coretx/radio/crsf_baud.hpp"
#include <algorithm>
#include <string_view>

namespace coretx {

enum class InputMode : std::uint8_t {
    off,
    pot,
    pot_detent,
    two_position,
    three_position,
    six_position,
    bluetooth
};
enum class DigitalInputMode : std::uint8_t { off, two_position, three_position, momentary };
inline constexpr std::size_t digital_input_count = physical_switch_count - auxiliary_count;
static_assert(2 * digital_input_count <= 32);
inline constexpr std::uint32_t unchecked_hardware_revision = (1U << 25) - 1U;
inline constexpr std::array<std::string_view, 3> digital_mode_names{"Off", "2pos", "3pos"};
inline constexpr std::array<std::string_view, 7> input_mode_names{"Off",  "Pot",  "Pot-D", "2pos",
                                                                  "3pos", "6pos", "BT"};
inline constexpr std::array<std::string_view, auxiliary_count> auxiliary_names{
    "SA", "SB", "SC", "SD", "VRA", "VRB", "VRC", "VRD", "VRE", "VRF", "VRG"};
inline constexpr std::array<std::uint32_t, 5> bluetooth_baudrates{9'600, 19'200, 38'400, 57'600,
                                                                  115'200};
inline constexpr std::size_t virtual_analog_count = 6;
inline constexpr std::size_t virtual_analog_base = 16;
inline constexpr std::size_t bluetooth_analog_count = 5 + virtual_analog_count;
using BluetoothAnalogs = std::array<std::int16_t, bluetooth_analog_count>;
inline constexpr std::array<std::string_view, virtual_analog_count> virtual_analog_names{
    "VRH", "VRI", "VRJ", "VRK", "VRL", "VRM"};
[[nodiscard]] constexpr std::size_t bluetooth_analog_source(const std::size_t index) noexcept {
    return index < 5 ? 10 + index : virtual_analog_base + index - 5;
}

inline constexpr std::array<std::uint8_t, 5> backlight_timeouts{0, 10, 30, 60, 120};
inline constexpr std::uint8_t default_backlight_timeout = 2;
inline constexpr std::uint8_t unset_crsf_baud = 0xFF;

struct InputSetup {
    bool extra_analog{};
    bool external_module{true};
    bool external_module_inverted{};
    bool bluetooth{};
    std::uint8_t bluetooth_baud{};
    std::uint8_t bluetooth_virtual{};
    std::array<InputMode, auxiliary_count> modes{
        InputMode::two_position, InputMode::two_position, InputMode::three_position,
        InputMode::two_position, InputMode::pot,          InputMode::pot};
    bool trim_beep{true};
    std::uint8_t backlight_timeout{default_backlight_timeout};
    std::uint8_t crsf_baud{unset_crsf_baud};
#if (defined(CORETX_X9E) && CORETX_X9E) || (defined(CORETX_MULTI_CRSF) && CORETX_MULTI_CRSF)
    bool crsf2_enabled{};
    std::uint8_t crsf2_baud{crsf::crsf_default_baudrate_index};
    bool crsf3_enabled{};
    std::uint8_t crsf3_baud{crsf::crsf_default_baudrate_index};
#endif
    using DigitalModes = std::conditional_t<firmware::features::x9e, std::uint32_t, std::uint16_t>;
    DigitalModes digital_modes{};
    std::uint32_t hardware_revision{};
    std::array<AnalogCalibration, auxiliary_count> calibration = [] {
        std::array<AnalogCalibration, auxiliary_count> values{};
        values.fill({0, 2048, 4095});
        return values;
    }();
    constexpr explicit InputSetup(const bool sb_three_position = false) noexcept {
        if (sb_three_position) {
            modes[1] = InputMode::three_position;
        }
    }
    [[nodiscard]] constexpr DigitalInputMode digital_mode(const std::size_t index) const noexcept {
        return static_cast<DigitalInputMode>((digital_modes >> (2U * index)) & 3U);
    }
    constexpr void set_digital_mode(const std::size_t index, const DigitalInputMode mode) noexcept {
        const auto shift = 2U * index;
        digital_modes = static_cast<DigitalModes>((digital_modes & ~(3U << shift)) |
                                                  (static_cast<unsigned>(mode) << shift));
    }
    friend constexpr bool operator==(const InputSetup&, const InputSetup&) = default;
};

[[nodiscard]] constexpr bool digital_three_position(const std::size_t index) noexcept {
    return firmware::features::x9e ? index != 1 && index != 3 : index == 0 || index == 2;
}

[[nodiscard]] constexpr InputSetup x9e_input_defaults() noexcept {
    InputSetup setup{true};
    std::fill_n(setup.modes.begin(), 4, InputMode::three_position);
    std::fill_n(setup.modes.begin() + 6, 4, InputMode::pot);
    setup.set_digital_mode(0, DigitalInputMode::three_position);
    setup.set_digital_mode(1, DigitalInputMode::two_position);
    setup.set_digital_mode(2, DigitalInputMode::three_position);
    setup.set_digital_mode(3, DigitalInputMode::momentary);
    setup.external_module = false;
    return setup;
}

[[nodiscard]] constexpr bool is_pot(const InputMode mode) noexcept {
    return (mode == InputMode::pot) || (mode == InputMode::pot_detent);
}
[[nodiscard]] constexpr bool same_input_hardware(const InputSetup& a,
                                                 const InputSetup& b) noexcept {
    return a.modes == b.modes && a.extra_analog == b.extra_analog &&
           a.digital_modes == b.digital_modes && a.external_module == b.external_module &&
           a.bluetooth == b.bluetooth && a.bluetooth_virtual == b.bluetooth_virtual;
}
[[nodiscard]] constexpr bool valid_input_setup(const InputSetup& setup) noexcept {
#if (defined(CORETX_X9E) && CORETX_X9E) || (defined(CORETX_MULTI_CRSF) && CORETX_MULTI_CRSF)
    if ((setup.crsf2_baud >= crsf::stm32_baudrate_count) ||
        (setup.crsf3_baud >= crsf::stm32_baudrate_count)) {
        return false;
    }
#endif
    if ((setup.hardware_revision >= unchecked_hardware_revision) ||
        (setup.backlight_timeout >= backlight_timeouts.size()) ||
        (setup.bluetooth_baud >= bluetooth_baudrates.size()) ||
        (setup.bluetooth_virtual >= (1U << virtual_analog_count))) {
        return false;
    }
    if ((setup.digital_modes >> (2U * digital_input_count)) != 0) {
        return false;
    }
    for (std::size_t i{0}; i < digital_input_count; ++i) {
        const auto mode = setup.digital_mode(i);
        if ((!firmware::features::x9e && mode > DigitalInputMode::three_position) ||
            (mode == DigitalInputMode::three_position &&
             (!digital_three_position(i) ||
              (!firmware::features::x9e && setup.digital_mode(i + 1) != DigitalInputMode::off)))) {
            return false;
        }
    }
    for (std::size_t i{0}; i < auxiliary_count; ++i) {
        const auto& axis = setup.calibration[i];
        if ((setup.modes[i] > InputMode::bluetooth) ||
            (firmware::features::x9e && i >= 10 && setup.modes[i] != InputMode::off &&
             !is_pot(setup.modes[i])) ||
            ((setup.modes[i] == InputMode::bluetooth) && (i < 6)) ||
            (axis.minimum >= axis.center) || (axis.center >= axis.maximum) || (axis.maximum > 4095)) {
            return false;
        }
    }
    return true;
}
[[nodiscard]] constexpr std::int16_t
decode_pot(const std::uint16_t raw, const AnalogCalibration axis, const bool detent) noexcept {
    const std::int32_t center =
        detent ? axis.center
               : static_cast<std::int32_t>((std::uint32_t{axis.minimum} + axis.maximum) / 2U);
    const auto sample = std::clamp<std::int32_t>(raw, axis.minimum, axis.maximum);
    const auto distance = sample < center ? center - sample : sample - center;
    const auto span = sample < center ? center - axis.minimum : axis.maximum - center;
    const auto magnitude = (distance * resolution + span / 2) / span;
    return static_cast<std::int16_t>(sample < center ? -magnitude : magnitude);
}
[[nodiscard]] constexpr SwitchPosition pot_switch_position(const std::int16_t value,
                                                           const SwitchPosition previous) noexcept {
    constexpr int enter = (33 * resolution + 50) / 100;
    constexpr int release = (28 * resolution + 50) / 100;
    if (value < -enter) {
        return SwitchPosition::up;
    }
    if (value > enter) {
        return SwitchPosition::down;
    }
    if (previous == SwitchPosition::up && value < -release) {
        return previous;
    }
    if (previous == SwitchPosition::down && value > release) {
        return previous;
    }
    return SwitchPosition::middle;
}

[[nodiscard]] constexpr SwitchPosition decode_input_switch(const std::uint16_t raw,
                                                           const InputMode mode,
                                                           const AnalogCalibration axis) noexcept {
    if (mode == InputMode::two_position) {
        return raw < axis.center ? SwitchPosition::up : SwitchPosition::down;
    }
    const auto sample = std::clamp<std::int32_t>(raw, axis.minimum, axis.maximum) - axis.minimum;
    const auto span = static_cast<std::int32_t>(axis.maximum) - axis.minimum + 1;
    if (mode == InputMode::six_position) {
        return static_cast<SwitchPosition>(2 + std::min<std::int32_t>(5, sample * 6 / span));
    }
    return (sample * 3) < span         ? SwitchPosition::up
           : (sample * 3) < (span * 2) ? SwitchPosition::middle
                                       : SwitchPosition::down;
}

} // namespace coretx
