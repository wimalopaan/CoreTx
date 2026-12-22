// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f2/pin.hpp"

#include <array>

namespace coretx::t12 {

// EdgeTX bba5f762bf05b948d2f44b110eba100763b19b59: hw_defs/t12.json and taranis/hal.h.
using stm32f2::Pin;
using enum stm32f2::Port;

inline constexpr Pin power_hold{d, 0};
inline constexpr Pin power_switch{d, 1};
inline constexpr Pin internal_power{c, 6};
inline constexpr Pin external_power{d, 8};
inline constexpr Pin internal_tx{b, 10};
inline constexpr Pin internal_rx{b, 11};
inline constexpr Pin external_tx{a, 7};
inline constexpr Pin crsf_direction{d, 4}; // Low: receive, high: drive the bay S.Port line.
inline constexpr Pin crsf_tx{d, 5}, crsf_rx{d, 6}; // USART2 AF7.
inline constexpr Pin eeprom_scl{b, 6}, eeprom_sda{b, 7}, eeprom_wp{b, 9};
inline constexpr std::uint8_t eeprom_address = 0x51;
inline constexpr std::size_t eeprom_capacity = 32'768;
struct CrsfPins {
    inline static constexpr auto tx = crsf_tx, rx = crsf_rx, direction = crsf_direction;
    inline static constexpr auto power = external_power;
    inline static constexpr bool active_high = true;
};
inline constexpr Pin backlight{d, 13}; // Active high.
inline constexpr Pin haptic{b, 8};
inline constexpr Pin audio_mute{e, 12};
inline constexpr Pin audio_output{a, 4};
inline constexpr Pin usb_vbus{a, 9}, usb_dm{a, 11}, usb_dp{a, 12};
inline constexpr std::uint32_t hse_mhz = 12;

[[nodiscard]] constexpr std::int32_t battery_millivolts(const std::uint16_t raw,
                                                       const std::int32_t offset = 0) noexcept {
    // Nominal stock circuit: 3.3 V reference, 499k/160k divider and 500 mV MOSFET offset.
    constexpr auto denominator = 4096U * 8U;
    const auto millivolts = (std::uint64_t{raw} * (165U * 659U) + denominator / 2U) / denominator;
    const auto adjusted = static_cast<std::int32_t>(millivolts) + 500 + offset;
    return raw != 0 && adjusted > 0 ? adjusted : 0;
}
namespace lcd {
inline constexpr Pin select{a, 15};
inline constexpr Pin reset{d, 12};
inline constexpr Pin data_command{c, 11};
inline constexpr Pin clock{c, 10};
inline constexpr Pin data{c, 12};
} // namespace lcd
struct LcdPins {
    inline static constexpr auto lcd_cs = lcd::select, lcd_reset = lcd::reset;
    inline static constexpr auto lcd_a0 = lcd::data_command, lcd_clock = lcd::clock;
    inline static constexpr auto lcd_data = lcd::data;
    inline static constexpr std::array backlights{backlight};
    inline static constexpr int lcd_width = 128;
    inline static constexpr unsigned lcd_reset_us = 150'000, lcd_start_us = 300'000;
    // Vertically inverted ST7565-compatible panel, contrast 25 - 10.
    inline static constexpr std::array<std::uint8_t, 14> lcd_commands{
        0xE2, 0xA0, 0xC8, 0xF8, 0x00, 0xA3, 0x22, 0x2F, 0x24, 0x81, 0x0A, 0xA6, 0x81, 0x0F};
};

struct Analog {
    Pin pin;
    std::uint8_t channel;
    bool inverted;
};
inline constexpr std::array<Analog, 7> analogs{{
    {{a, 3}, 3, true},  // LH
    {{a, 2}, 2, false}, // LV
    {{a, 0}, 0, true},  // RV
    {{a, 1}, 1, false}, // RH
    {{b, 0}, 8, false}, // S1
    {{a, 6}, 6, false}, // S2
    {{c, 0}, 10, false} // Battery divider, not an axis.
}};
// EXIT, ENTER, UP, DOWN, LEFT, RIGHT; all active low.
inline constexpr std::array<Pin, 6> keys{{{d, 2}, {e, 10}, {e, 9}, {e, 11}, {d, 7}, {d, 3}}};
// T1..T4, decrement then increment; all active low.
inline constexpr std::array<Pin, 8> trims{
    {{d, 15}, {c, 1}, {e, 6}, {e, 5}, {c, 3}, {c, 2}, {e, 3}, {e, 4}}};
struct Switch {
    Pin high;
    Pin low;
};
inline constexpr std::array<Switch, 4> three_position{
    {{{e, 13}, {e, 7}}, {{a, 5}, {e, 15}}, {{e, 0}, {d, 11}}, {{e, 2}, {e, 1}}}};
inline constexpr std::array<Pin, 2> two_position{{{e, 14}, {d, 14}}}; // SG, SH.

struct Snapshot {
    std::array<std::uint16_t, 7> adc{};
    std::array<std::uint8_t, 4> switch_contacts{};
    std::uint8_t binary_switches{};
    std::uint8_t keys{};
    std::uint8_t trims{};
    bool power_pressed{};
};

} // namespace coretx::t12
