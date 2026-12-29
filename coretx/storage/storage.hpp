// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/core/controls.hpp"

#include <span>

namespace coretx::storage {

inline constexpr std::size_t slot_size =
    (firmware::features::t12 || firmware::features::x9e) ? 2048 : 1024;
inline constexpr std::size_t header_size = 16;
inline constexpr std::uint16_t oldest_format_version = 6;
inline constexpr std::uint16_t telemetry_format_version =
    firmware::features::x9e ? 19 : firmware::features::t12 ? 17 : 16;
inline constexpr std::uint16_t pre_switch_labels_format =
    firmware::features::x9e ? 23 : telemetry_format_version + !firmware::features::minimal_sender_ui;
inline constexpr std::uint16_t switch_labels_format = pre_switch_labels_format + 1;
inline constexpr std::uint16_t pre_elrs_bind_format =
    pre_switch_labels_format + 2 * firmware::features::switch_labels;
inline constexpr std::uint16_t pre_elrs_arming_format =
    pre_elrs_bind_format + !firmware::features::minimal_sender_ui;
inline constexpr std::uint16_t elrs_arming_format = firmware::features::minimal_sender_ui ? 21
    : firmware::features::x9e ? 28 : firmware::features::t12 ? 27
    : firmware::features::pocket ? 24 : 22;
inline constexpr std::uint16_t format_version = elrs_arming_format +
    (!firmware::features::minimal_sender_ui && firmware::features::i6_switch_labels);
// Native X9E models and portable snapshots share switch numbering from format 23.
inline constexpr std::uint16_t x9e_expanded_controls_format = 23;
using Record = std::array<std::uint8_t, slot_size>;

struct State {
    Model model{};
    ControlSetup setup{};
};

enum class Error : std::uint8_t {
    none,
    empty,
    truncated,
    magic,
    version,
    obsolete,
    length,
    checksum,
    field,
    model,
    setup,
    no_valid_slot,
    generation,
    module_unavailable
};

struct Status {
    Error code{Error::none};
    std::size_t offset{};

    [[nodiscard]] constexpr explicit operator bool() const noexcept { return code == Error::none; }
};

struct SlotInfo {
    Status status{};
    std::uint32_t generation{};

    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return static_cast<bool>(status);
    }
};

struct Selection {
    Status status{};
    std::array<Status, 2> slots{};
    std::uint8_t slot{};
    std::uint32_t generation{};

    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return static_cast<bool>(status);
    }
};

[[nodiscard]] constexpr Status validate(const Model& model, const ControlSetup& setup) noexcept;
[[nodiscard]] constexpr Status validate(const State& state) noexcept;
[[nodiscard]] constexpr std::uint32_t crc32(const std::span<const std::uint8_t>& data) noexcept;
[[nodiscard]] constexpr Status encode(const Model& model, const ControlSetup& setup,
                                      std::uint32_t generation, Record& record) noexcept;
[[nodiscard]] constexpr Status encode(const State& state, std::uint32_t generation,
                                      Record& record) noexcept;
// Decodes in place without a State temporary; failed decoding may leave partial values.
[[nodiscard]] constexpr SlotInfo decode_parts(const std::span<const std::uint8_t>& record,
                                              Model& model, ControlSetup& setup) noexcept;
// Failed decoding leaves state unchanged.
[[nodiscard]] constexpr SlotInfo decode(const std::span<const std::uint8_t>& record,
                                        State& state) noexcept;
[[nodiscard]] constexpr SlotInfo inspect(const std::span<const std::uint8_t>& record) noexcept;
// Chooses the newer valid slot; identical tells whether equal generations have equal contents.
[[nodiscard]] constexpr Selection select_slots(SlotInfo first, SlotInfo second,
                                               bool identical) noexcept;
[[nodiscard]] constexpr Selection select(const std::span<const std::uint8_t>& first,
                                         const std::span<const std::uint8_t>& second) noexcept;
// Scratch is overwritten even on failure; success leaves the selected state.
[[nodiscard]] constexpr Selection select_into(const std::span<const std::uint8_t>& first,
                                              const std::span<const std::uint8_t>& second,
                                              State& scratch) noexcept;
[[nodiscard]] constexpr const char* error_message(const Error& error) noexcept;

} // namespace coretx::storage

#include "coretx/storage/detail/storage_impl.hpp"
