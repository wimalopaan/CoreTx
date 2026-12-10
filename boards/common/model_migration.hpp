// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/model_format.hpp"

namespace coretx::firmware::model_migration {
inline constexpr std::uint16_t address = models::directory_base + 128;
inline constexpr std::size_t record_size = 64;
inline constexpr std::uint32_t magic = 0x3156474D; // MGV1.
using Record = std::array<std::uint8_t, record_size>;
enum class Kind : std::uint8_t { conversion = 1, reset = 2 };
enum class Status : std::uint8_t { empty, valid, invalid };
struct Info {
    Kind kind{};
    std::uint16_t target{};
};

constexpr void map_sticks(Model& model,
                          const std::array<std::uint8_t, trim_count>& mapping) noexcept {
    const auto source = [&](Source& value) constexpr {
        if ((value.kind == SourceKind::analog) && (value.index < trim_count)) {
            value.index = mapping[value.index];
        }
    };
    for (auto& input : model.inputs) {
        source(input.source);
        if (input.trim >= TrimSource::stick1 && input.trim <= TrimSource::stick4) {
            const auto index =
                static_cast<std::size_t>(input.trim) - static_cast<std::size_t>(TrimSource::stick1);
            input.trim = static_cast<TrimSource>(static_cast<std::size_t>(TrimSource::stick1) +
                                                 mapping[index]);
        }
    }
    for (auto& mix : model.mixes) {
        source(mix.source);
    }
    for (auto& logical : model.logical_switches) {
        if (!coretx::detail::boolean_function(logical.function) && logical.a < trim_count) {
            logical.a = mapping[logical.a];
        }
    }
    const auto trims = model.trims;
    for (std::size_t i{0}; i < trim_count; ++i) {
        model.trims[mapping[i]] = trims[i];
    }
}
static_assert((address % record_size) == 0);
static_assert(address + record_size <= models::memory_size);

constexpr void encode(const Kind kind, const std::uint16_t target, Record& record) noexcept {
    record.fill(0xFF);
    coretx::storage::detail::Writer out{record};
    out.word(magic);
    out.field(std::uint8_t{1});
    out.field(kind);
    out.field(target);
    coretx::storage::detail::Writer crc{std::span{record}.last(4)};
    crc.word(coretx::storage::crc32(std::span{record}.first(record_size - 4)));
}

[[nodiscard]] constexpr Status decode(const Record& record, Info& info) noexcept {
    if (std::all_of(record.begin(), record.end(), [](const auto b) { return b == 0xFF; })) {
        return Status::empty;
    }
    coretx::storage::detail::Reader in{record};
    coretx::storage::detail::Reader crc{std::span{record}.last(4)};
    std::uint32_t identifier{}, checksum{};
    std::uint8_t version{};
    in.word(identifier);
    in.field(version);
    in.field(info.kind);
    in.field(info.target);
    crc.word(checksum);
    if ((identifier != magic) || (version != 1) ||
        ((info.kind != Kind::conversion) && (info.kind != Kind::reset)) ||
        !std::all_of(record.begin() + 8, record.end() - 4,
                     [](const auto b) { return b == 0xFF; }) ||
        (checksum != coretx::storage::crc32(std::span{record}.first(record_size - 4)))) {
        return Status::invalid;
    }
    return Status::valid;
}
} // namespace coretx::firmware::model_migration
