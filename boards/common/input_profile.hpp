// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/hardware.hpp"
#include "coretx/core/input_setup.hpp"

namespace coretx::firmware {

struct InputProfile {
    std::size_t optional_analogs{};
    std::size_t fixed_analogs{};
    std::size_t digital_slots{2}; // Includes slots retained for legacy input records.
    bool trim_buttons{true};
    bool external_module_active_high{};
    std::uint8_t external_module_digital_mask{};
    std::uint8_t swd_digital_mask{};

    [[nodiscard]] constexpr std::size_t extra_adc_count() const noexcept {
        return fixed_analogs + (features::extended_inputs ? optional_analogs : 0U);
    }
    [[nodiscard]] constexpr bool external_module_input(const std::size_t index) const noexcept {
        return ((external_module_digital_mask >> index) & 1U) != 0;
    }
    [[nodiscard]] constexpr bool swd_input(const std::size_t index) const noexcept {
        return ((swd_digital_mask >> index) & 1U) != 0;
    }
};

namespace input_profiles {
inline constexpr InputProfile i6x{.optional_analogs = 4};
// On i6S, the first two digital slots reuse SWD and slots 2/3 share the external module bay.
inline constexpr InputProfile i6s{.optional_analogs = 5,
                                  .digital_slots = 5,
                                  .trim_buttons = false,
                                  .external_module_active_high = true,
                                  .external_module_digital_mask = (1U << 2) | (1U << 3),
                                  .swd_digital_mask = 0b11};
inline constexpr InputProfile x9e{.fixed_analogs = 6, .digital_slots = 14};
inline constexpr InputProfile fixed{}; // FS-i6, Pocket and T12 have no optional analog bank.
inline constexpr InputProfile web_i6{.swd_digital_mask = 0b11};
} // namespace input_profiles

inline constexpr bool virtual_i6 = features::web_input_help && features::minimal_sender_ui;

#if defined(CORETX_POCKET) && CORETX_POCKET
inline constexpr auto input_profile = input_profiles::fixed;
#else
inline constexpr auto input_profile =
    features::x9e ? input_profiles::x9e
    : virtual_i6 ? input_profiles::web_i6
    : features::t12 || features::minimal_sender_ui ? input_profiles::fixed
    : features::i6s ? input_profiles::i6s : input_profiles::i6x;
#endif
static_assert(input_profile.digital_slots <= digital_input_count);
inline constexpr std::size_t adc_input_count = battery_index + 1 + input_profile.extra_adc_count();

} // namespace coretx::firmware
