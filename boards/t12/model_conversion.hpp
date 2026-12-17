// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/model_codec.hpp"
#include "boards/common/model_migration.hpp"

namespace coretx::t12 {
namespace model_conversion {
namespace models = firmware::models;
namespace migration = firmware::model_migration;

inline constexpr std::size_t page_size = 64;

[[nodiscard]] constexpr bool erased(const std::span<const std::uint8_t> bytes) noexcept {
    return std::ranges::all_of(bytes, [](const auto value) { return value == 0xFF; });
}

[[nodiscard]] constexpr bool valid_directory(const std::span<const std::uint8_t> bytes) noexcept {
    storage::detail::Reader in{bytes};
    std::uint32_t magic{}, crc{};
    std::uint8_t version{}, slot{};
    in.word(magic);
    in.field(version);
    in.field(slot);
    storage::detail::Reader tail{bytes.last(4)};
    tail.word(crc);
    return magic == models::directory_magic && version == 1 && slot < models::count &&
           erased(bytes.subspan(10, page_size - 14)) &&
           crc == storage::crc32(bytes.first(page_size - 4));
}

[[nodiscard]] inline bool uses_current_layout(const std::span<const std::uint8_t> source) noexcept {
    if (valid_directory(source.subspan(models::directory_base, page_size)) ||
        valid_directory(source.subspan(models::directory_base + page_size, page_size))) {
        return true;
    }
    for (std::size_t slot{}; slot < models::count; ++slot) {
        for (std::size_t bank{}; bank < 2; ++bank) {
            storage::detail::Reader header{source.subspan(models::bank_address(slot, bank), 6)};
            std::uint32_t magic{};
            header.word(magic);
            if (magic == models::magic && header.byte() >= 16 && header.byte() == slot) {
                return true;
            }
        }
    }
    return false;
}

[[nodiscard]] inline const char* upgrade_current_layout(const std::span<const std::uint8_t> source,
                                                        const std::span<std::uint8_t> target,
                                                        afhds2a::TxId transmitter) noexcept {
    std::ranges::copy(source, target.begin());
    models::Data data{models::empty_model};
    models::Record record{};
    bool converted{};
    for (std::size_t slot{}; slot < models::count; ++slot) {
        std::array<models::Info, 2> banks{};
        bool damaged{};
        for (std::size_t bank{}; bank < banks.size(); ++bank) {
            const auto offset = models::bank_address(slot, bank);
            std::ranges::copy(source.subspan(offset, record.size()), record.begin());
            storage::detail::Reader id{record, 12};
            afhds2a::TxId recorded{};
            id.word(recorded.value);
            const auto status = models::decode<true>(
                record, slot, transmitter.value == 0 ? recorded : transmitter, data, banks[bank]);
            if (status == 0) {
                continue;
            }
            if (status == 3 || status == 4 ||
                (status == 1 && (record[4] < 16 || record[4] > models::format_version))) {
                return "Unsupported model format";
            }
            auto destination = target.subspan(offset, record.size());
            if (status != 1) {
                damaged = true;
                std::ranges::fill(destination, 0xFF);
                continue;
            }
            transmitter = recorded;
            if (record[4] != models::format_version) {
                if (!models::encode(data, slot, banks[bank].present, banks[bank].generation,
                                    record)) {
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
    return converted ? nullptr : "No older models found";
}

// Work on separate images so validation never writes to the original storage.
[[nodiscard]] inline const char* convert(const std::span<const std::uint8_t> source,
                                         const std::span<std::uint8_t> target,
                                         afhds2a::TxId transmitter = {}) noexcept {
    if ((source.size() != models::legacy_memory_size && source.size() != models::memory_size) ||
        target.size() != models::memory_size) {
        return "Invalid storage size";
    }
    if (source.size() == models::memory_size) {
        if (!erased(source.subspan(migration::address, page_size))) {
            return "Migration pending";
        }
        if (uses_current_layout(source)) {
            return upgrade_current_layout(source, target, transmitter);
        }
    }
    if (!erased(source.subspan(models::legacy_directory_base + 128, page_size))) {
        return "Old migration pending";
    }
    const auto directory = source.subspan(models::legacy_directory_base, 2 * page_size);
    const auto first = valid_directory(directory.first(page_size));
    const auto second = valid_directory(directory.last(page_size));
    if (!first && !second && !erased(directory)) {
        return "Invalid old directory";
    }
    if (first && second) {
        storage::detail::Reader a{directory.first(page_size), 6};
        storage::detail::Reader b{directory.last(page_size), 6};
        std::uint32_t generation_a{}, generation_b{};
        a.word(generation_a);
        b.word(generation_b);
        if (generation_b - generation_a == 0x80000000U ||
            (generation_a == generation_b && directory[5] != directory[page_size + 5])) {
            return "Ambiguous directory";
        }
    }
    std::ranges::fill(target, 0xFF);
    std::ranges::copy(source, target.begin());
    std::ranges::fill(target.subspan(models::base, models::legacy_directory_base - models::base),
                      0xFF);
    std::ranges::fill(target.subspan(models::t12_upper_banks,
                                     migration::address + page_size - models::t12_upper_banks),
                      0xFF);
    if (first) {
        std::ranges::copy(directory.first(page_size), target.begin() + models::directory_base);
    }
    if (second) {
        std::ranges::copy(directory.last(page_size),
                          target.begin() + models::directory_base + page_size);
    }
    models::Data data{models::empty_model};
    models::Record converted{};
    std::array<std::uint8_t, models::legacy_record_size> legacy{};
    bool found{};
    for (std::size_t slot{0}; slot < models::count; ++slot) {
        std::array<models::Info, 2> banks{};
        bool damaged{};
        for (std::size_t bank{0}; bank < banks.size(); ++bank) {
            const auto offset = models::legacy_base + (slot * 2 + bank) * legacy.size();
            std::ranges::copy(source.subspan(offset, legacy.size()), legacy.begin());
            storage::detail::Reader id{legacy, 12};
            afhds2a::TxId recorded{};
            id.word(recorded.value);
            const auto status = models::decode<false, true>(
                legacy, slot, transmitter.value == 0 ? recorded : transmitter, data, banks[bank]);
            if (status == 0) {
                continue;
            }
            if (status == 3 || status == 4) {
                return "Need T12 format 15";
            }
            if (status != 1) {
                damaged = true;
                continue;
            }
            found = true;
            transmitter = recorded;
            if (!models::encode(data, slot, banks[bank].present, banks[bank].generation,
                                converted)) {
                return "Model cannot be encoded";
            }
            std::ranges::copy(converted, target.begin() + models::bank_address(slot, bank));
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
    return found ? nullptr : "No format 15 models";
}
} // namespace model_conversion
} // namespace coretx::t12
