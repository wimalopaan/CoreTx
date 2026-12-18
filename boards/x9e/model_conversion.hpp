// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/model_migration.hpp"
#include "boards/common/native_model_conversion.hpp"

namespace coretx::x9e {

[[nodiscard]] inline const char* convert_models(const std::span<const std::uint8_t> source,
                                                const std::span<std::uint8_t> target,
                                                const afhds2a::TxId transmitter = {}) noexcept {
    namespace models = firmware::models;
    namespace migration = firmware::model_migration;
    static_assert(models::format_version == 25);
    if (source.size() != models::memory_size || target.size() != models::memory_size) {
        return "Invalid EEPROM size";
    }
    if (!std::ranges::all_of(source.subspan(migration::address, migration::record_size),
                             [](std::uint8_t byte) { return byte == 0xFF; })) {
        return "Migration pending; restore backup";
    }
    return models::upgrade_native_models(source, target, transmitter, 17);
}

} // namespace coretx::x9e
