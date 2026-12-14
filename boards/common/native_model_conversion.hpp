// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/model_codec.hpp"

namespace coretx::firmware::models {

// Upgrade in a separate image; the original remains available if validation or writing fails.
[[nodiscard]] inline const char* upgrade_native_models(const std::span<const std::uint8_t> source,
                                                       const std::span<std::uint8_t> target,
                                                       afhds2a::TxId transmitter,
                                                       const std::uint8_t old_version) noexcept {
    std::ranges::copy(source, target.begin());
    Data data{empty_model};
    Record record{};
    bool converted{};
    for (std::size_t slot{}; slot < count; ++slot) {
        std::array<Info, 2> banks{};
        bool damaged{};
        for (std::size_t bank{}; bank < banks.size(); ++bank) {
            const auto offset = bank_address(slot, bank);
            std::ranges::copy(source.subspan(offset, record.size()), record.begin());
            storage::detail::Reader id{record, 12};
            afhds2a::TxId recorded{};
            id.word(recorded.value);
            const auto status = decode<true>(
                record, slot, transmitter.value == 0 ? recorded : transmitter, data, banks[bank]);
            if (status == 0) {
                continue;
            }
            if (status == 3 || status == 4 ||
                (status == 1 && record[4] != old_version && record[4] != format_version)) {
                return "Unsupported model format";
            }
            auto destination = target.subspan(offset, record.size());
            if (status != 1) {
                damaged = true;
                std::ranges::fill(destination, 0xFF);
                continue;
            }
            transmitter = recorded;
            if (record[4] == old_version) {
                if (!encode(data, slot, banks[bank].present, banks[bank].generation, record)) {
                    return "Model cannot be encoded";
                }
                std::ranges::copy(record, destination.begin());
                converted = true;
            }
        }
        if (damaged && !banks[0].valid && !banks[1].valid) {
            return "Damaged model slot";
        }
        if (banks[0].valid && banks[1].valid) {
            const auto delta = banks[1].generation - banks[0].generation;
            if (delta == 0x80000000U || (delta == 0 && banks[0].checksum != banks[1].checksum)) {
                return "Ambiguous model banks";
            }
        }
    }
    return converted ? nullptr : features::x9e ? "No format 17 models" : "No format 16 models";
}

} // namespace coretx::firmware::models
