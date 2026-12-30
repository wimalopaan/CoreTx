// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/storage/storage.hpp"

namespace coretx::firmware::models {
inline constexpr std::size_t count = 8;
inline constexpr std::size_t legacy_record_size = 768;
inline constexpr bool wide_layout = features::t12 || features::x9e;
inline constexpr std::size_t record_size = wide_layout ? 1792 : legacy_record_size;
// The native journal and the portable core snapshot have independent formats.
inline constexpr std::uint8_t previous_format_version = features::x9e ? 19 : wide_layout ? 17 : 16;
inline constexpr bool native_telemetry_layout = !features::minimal_sender_ui;
inline constexpr std::uint8_t telemetry_format_version = previous_format_version + 1;
inline constexpr std::uint8_t full_favorites_format_version =
    native_telemetry_layout ? telemetry_format_version + 1 : previous_format_version;
inline constexpr std::uint8_t channel_blocks_format_version =
    full_favorites_format_version + features::x9e;
inline constexpr std::uint8_t pre_switch_labels_format = channel_blocks_format_version + features::x9e;
inline constexpr std::uint8_t legacy_format_version =
    pre_switch_labels_format + 2 * features::switch_labels;
inline constexpr bool receiver_output_layout = !wide_layout && !features::pocket;
inline constexpr std::uint8_t original_i6_legacy_format = 16;
inline constexpr std::uint8_t original_i6_receiver_output_format = 17;
inline constexpr std::uint8_t original_i6_arming_format = 25;
inline constexpr std::uint8_t original_i6_telemetry_format = 28;
inline constexpr std::uint8_t flysky_elrs_arming_format = 26;
inline constexpr std::uint8_t flysky_labeled_elrs_arming_format = 27;
inline constexpr std::uint8_t receiver_output_format =
    features::minimal_sender_ui ? original_i6_receiver_output_format : 21;
inline constexpr std::uint8_t output_names_format = legacy_format_version + features::output_names;
inline constexpr std::uint8_t pre_elrs_bind_format = receiver_output_layout
    ? receiver_output_format + features::i6_switch_labels : output_names_format;
inline constexpr std::uint8_t flysky_elrs_bind_format = 23;
inline constexpr std::uint8_t elrs_bind_format = receiver_output_layout
    ? flysky_elrs_bind_format : output_names_format + 1;
inline constexpr std::uint8_t pre_elrs_arming_format =
    features::minimal_sender_ui ? pre_elrs_bind_format
                                : elrs_bind_format + (receiver_output_layout && features::i6_switch_labels)
                                      + features::x9e;
inline constexpr std::uint8_t elrs_arming_format = features::minimal_sender_ui ? 25
    : features::x9e ? 31 : features::t12 ? 30 : features::pocket ? 28
    : flysky_elrs_arming_format;
inline constexpr std::uint8_t format_version =
    features::minimal_sender_ui ? original_i6_telemetry_format
    : elrs_arming_format + features::i6_switch_labels;

[[nodiscard]] constexpr auto switch_labels_format(std::uint8_t version) noexcept {
    if constexpr (receiver_output_layout) {
        if (version >= elrs_arming_format) {
            return version == flysky_labeled_elrs_arming_format
                ? legacy_format_version : pre_switch_labels_format;
        }
        if (version >= receiver_output_format) {
            const bool labeled = version == receiver_output_format + 1 ||
                                 version == flysky_elrs_bind_format + 1;
            return labeled ? legacy_format_version : pre_switch_labels_format;
        }
    }
    return version;
}
inline constexpr std::uint16_t legacy_base = 2304;
inline constexpr std::uint16_t base = wide_layout ? 2048 : legacy_base;
inline constexpr std::size_t legacy_memory_size = 16'384;
inline constexpr std::size_t memory_size = wide_layout ? 32'768 : legacy_memory_size;
inline constexpr std::uint16_t legacy_directory_base = legacy_base + count * 2 * legacy_record_size;
// Preserve the legacy directory and sender-settings journals between the two groups of banks.
inline constexpr std::uint16_t t12_upper_banks = 15360;
inline constexpr std::size_t bank_gap =
    wide_layout ? t12_upper_banks - legacy_directory_base : 0;
inline constexpr std::uint16_t directory_base = base + count * 2 * record_size + bank_gap;
static_assert(!wide_layout || (legacy_directory_base - base) % record_size == 0);
[[nodiscard]] constexpr std::uint16_t bank_address(const std::size_t slot,
                                                   const std::size_t bank) noexcept {
    const auto offset = base + (slot * 2 + bank) * record_size;
    return static_cast<std::uint16_t>(offset + (offset >= legacy_directory_base ? bank_gap : 0));
}
inline constexpr std::uint32_t magic = 0x314C444D;           // MDL1.
inline constexpr std::uint32_t directory_magic = 0x31524944; // DIR1.
} // namespace coretx::firmware::models
