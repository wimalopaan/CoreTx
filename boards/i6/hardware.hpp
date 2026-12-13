// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/kl16/gpio.hpp"

#include <array>

namespace coretx::i6 {

using kl16::Pin;
using kl16::Port;

inline constexpr Pin backlight{Port::b, 0};
inline constexpr Pin buzzer{Port::a, 12};
inline constexpr Pin osc_in{Port::a, 18};
inline constexpr Pin osc_out{Port::a, 19};
inline constexpr Pin bind{Port::a, 5};
inline constexpr std::array matrix_drives{Pin{Port::b, 1}, Pin{Port::b, 2}, Pin{Port::b, 3}};
inline constexpr std::array matrix_senses{Pin{Port::b, 16}, Pin{Port::b, 17}, Pin{Port::b, 18},
                                          Pin{Port::b, 19}};
inline constexpr std::array switches{Pin{Port::d, 0}, Pin{Port::c, 1}, Pin{Port::d, 4}};
inline constexpr Pin se{Port::a, 3};
inline constexpr Pin sf{Port::a, 0};
inline constexpr std::array rf_disable{Pin{Port::e, 0}, Pin{Port::e, 1}};
inline constexpr Pin rf_select{Port::c, 4};
inline constexpr Pin rf0{Port::c, 7};
inline constexpr Pin rf1{Port::c, 3};

struct LcdPins {
    static constexpr Pin select{Port::a, 4};
    static constexpr Pin reset{Port::d, 7};
    static constexpr Pin rs{Port::a, 13};
    static constexpr Pin rw{Port::e, 31};
    static constexpr Pin strobe{Port::e, 30};
    static constexpr auto backlight = i6::backlight;
    static constexpr std::array data{Pin{Port::e, 18}, Pin{Port::e, 19}, Pin{Port::e, 20},
                                     Pin{Port::e, 21}, Pin{Port::c, 8},  Pin{Port::c, 9},
                                     Pin{Port::c, 10}, Pin{Port::c, 11}};
};

struct AdcInput {
    Pin pin;
    std::uint8_t channel;
    bool bank_b;
};

// Pin identities, not the conflicting legacy ELE/THR names in erfly6.
inline constexpr std::array analogs{
    AdcInput{{Port::d, 6}, 7, true},  AdcInput{{Port::d, 5}, 6, true},
    AdcInput{{Port::d, 1}, 5, true},  AdcInput{{Port::c, 2}, 11, true},
    AdcInput{{Port::e, 22}, 3, true}, AdcInput{{Port::e, 23}, 7, false},
    AdcInput{{Port::e, 29}, 4, true}, AdcInput{{Port::c, 0}, 14, true}};

struct Snapshot {
    std::array<std::uint16_t, analogs.size()> adc{};
    std::array<std::uint8_t, matrix_drives.size()> pressed{};
    std::uint8_t switch_levels{};
};

} // namespace coretx::i6
