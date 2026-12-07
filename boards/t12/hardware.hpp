// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f2/registers.hpp"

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
inline constexpr Pin backlight{d, 13}; // Active low.
inline constexpr Pin haptic{b, 8};
inline constexpr Pin audio_mute{e, 12};
namespace lcd {
inline constexpr Pin select{a, 15};
inline constexpr Pin reset{d, 12};
inline constexpr Pin data_command{c, 11};
inline constexpr Pin clock{c, 10};
inline constexpr Pin data{c, 12};
} // namespace lcd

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
