// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/i6s/switch_names.hpp"
#include "boards/i6x/switch_names.hpp"
#include "coretx/features.hpp"

namespace coretx::firmware {

inline constexpr ui::SwitchNames t12_switch_names{
    "SA", "SB", "SC", "SD", "S1", "S2", "VRC", "VRD", "VRE", "VRF", "VRG",
    "SG", "SH", "", "", "", "TRH", "TRV", "TLV", "TLH"};
inline constexpr ui::SwitchNames x9e_switch_names{
    "SA", "SB", "SC", "SD", "F1", "F2", "S1", "S2", "LS", "RS", "VRG",
    "", "", "", "", "", "TRH", "TRV", "TLV", "TLH"};
// Names of the selected board; free of hardware headers so host-only UI code can use them.
inline constexpr const ui::SwitchNames& switch_names =
    features::x9e ? x9e_switch_names
    : features::t12 ? t12_switch_names : features::i6s ? i6s::switch_names : i6x::switch_names;

} // namespace coretx::firmware
