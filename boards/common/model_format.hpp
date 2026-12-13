// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/storage/storage.hpp"

namespace coretx::firmware::models {
inline constexpr std::size_t count = 8;
inline constexpr std::size_t legacy_record_size = 768;
inline constexpr std::size_t record_size = features::t12 ? 1792 : legacy_record_size;
// The native journal and the portable core snapshot have independent formats.
inline constexpr std::uint8_t format_version = features::t12 ? 17 : 16;
inline constexpr std::uint16_t legacy_base = 2304;
inline constexpr std::uint16_t base = features::t12 ? 2048 : legacy_base;
inline constexpr std::size_t legacy_memory_size = 16'384;
inline constexpr std::size_t memory_size = features::t12 ? 32'768 : legacy_memory_size;
inline constexpr std::uint16_t legacy_directory_base = legacy_base + count * 2 * legacy_record_size;
// Preserve the legacy directory and sender-settings journals between the two groups of banks.
inline constexpr std::uint16_t t12_upper_banks = 15360;
inline constexpr std::size_t bank_gap =
    features::t12 ? t12_upper_banks - legacy_directory_base : 0;
inline constexpr std::uint16_t directory_base = base + count * 2 * record_size + bank_gap;
static_assert(!features::t12 || (legacy_directory_base - base) % record_size == 0);
[[nodiscard]] constexpr std::uint16_t bank_address(const std::size_t slot,
                                                   const std::size_t bank) noexcept {
    const auto offset = base + (slot * 2 + bank) * record_size;
    return static_cast<std::uint16_t>(offset + (offset >= legacy_directory_base ? bank_gap : 0));
}
inline constexpr std::uint32_t magic = 0x314C444D;           // MDL1.
inline constexpr std::uint32_t directory_magic = 0x31524944; // DIR1.
} // namespace coretx::firmware::models
