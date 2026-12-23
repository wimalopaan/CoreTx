// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/i6s/switch_names.hpp"
#include "boards/i6x/switch_names.hpp"
#include "coretx/features.hpp"

namespace coretx::firmware {

inline constexpr ui::SwitchNames t12_switch_names{
    "SA", "SB", "SC", "SD", "S1", "S2", "VRC", "VRD", "VRE", "VRF", "VRG",
    "SG", "SH", "", "", "", "TRH", "TRV", "TLV", "TLH"};
inline constexpr std::array<std::string_view, 30> x9e_original_switch_names{
    "SA", "SB", "SC", "SD", "F1", "F2", "S1", "S2", "LS", "RS", "F3", "F4",
    "SE", "SF", "SG", "SH", "SI", "SJ", "SK", "SL", "SM", "SN", "SO", "SP", "SQ", "SR",
    "TRH", "TRV", "TLV", "TLH"};
inline constexpr auto x9e_switch_names = [] {
    ui::SwitchNames names{};
    if constexpr (features::x9e) {
        constexpr std::array<std::string_view, 30> positional{
            "L8", "L9", "R7", "R8", "L5", "R1", "S1", "S2", "LS", "RS", "F3", "F4",
            "L6", "L2", "R10", "R4", "L1", "L3", "L4", "L7", "L10", "R2", "R3", "R5", "R6", "R9",
            "TRH", "TRV", "TLV", "TLH"};
        std::ranges::copy(CORETX_ALTERNATE_LABELS ? positional : x9e_original_switch_names,
                          names.begin());
    }
    return names;
}();
// Names of the selected board; free of hardware headers so host-only UI code can use them.
inline constexpr const ui::SwitchNames& switch_names =
    features::x9e ? x9e_switch_names
    : features::t12 ? t12_switch_names : features::i6s ? i6s::switch_names : i6x::switch_names;

} // namespace coretx::firmware
