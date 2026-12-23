// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/model_format.hpp"
#include "boards/common/settings_storage.hpp"
#include "coretx/utility/time.hpp"

#include <algorithm>
#include <optional>

namespace coretx::x9e {

struct BatterySetup {
    std::uint8_t warning{};
    std::uint8_t full{84};
    static constexpr int limit = 199;
    constexpr bool operator==(const BatterySetup&) const = default;
};

struct BatteryReading {
    std::optional<unsigned> decivolts;
    unsigned bars{};
};

class TopStatus {
  public:
    constexpr void start(const TimestampUs now) noexcept {
        *this = {};
        sampled_ = now;
    }

    constexpr void tick(const TimestampUs now) noexcept {
        const auto elapsed = (now - sampled_).count();
        sampled_ = now;
        operating_ += elapsed;
        if (rf_slot_) hf_[*rf_slot_] += elapsed;
    }

    constexpr void rf_slot(const std::optional<std::size_t> slot) noexcept { rf_slot_ = slot; }
    constexpr void reset_hf(const std::size_t slot) noexcept { hf_[slot] = 0; }
    constexpr void load_operation(const std::uint32_t seconds) noexcept {
        operating_ += std::uint64_t{seconds} * us_per_second;
    }
    constexpr void reset_operation() noexcept { operating_ = 0; }
    [[nodiscard]] constexpr unsigned hf_seconds(const std::size_t slot) const noexcept {
        return static_cast<unsigned>(std::min<std::uint64_t>(hf_[slot] / us_per_second, 5999));
    }
    [[nodiscard]] constexpr std::uint32_t operation_seconds() const noexcept {
        return static_cast<std::uint32_t>(
            std::min<std::uint64_t>(operating_ / us_per_second, UINT32_MAX));
    }

    constexpr BatteryReading battery(const std::optional<std::int32_t> mv,
                                     const BatterySetup setup) noexcept {
        if (!mv || *mv <= 0) {
            low_battery_ = false;
            return {};
        }
        const auto threshold = 100 * setup.warning;
        low_battery_ = threshold != 0 && *mv < threshold + (low_battery_ ? 200 : 0);
        const auto full = 100 * setup.full;
        const auto empty = threshold != 0 ? threshold : full * 3 / 4;
        const auto usable = full - empty;
        const auto level = std::clamp<std::int32_t>(*mv - empty, 0, usable);
        const auto bars = static_cast<unsigned>((level * 5 + usable - 1) / usable);
        return {static_cast<unsigned>(std::min<std::int32_t>((*mv + 50) / 100, BatterySetup::limit)),
                low_battery_ ? (operating_ / 500'000 % 2 == 0 ? std::max(bars, 1U) : 0U) : bars};
    }

  private:
    static constexpr std::uint64_t us_per_second = 1'000'000;
    std::array<std::uint64_t, firmware::models::count> hf_{};
    std::uint64_t operating_{};
    TimestampUs sampled_{};
    std::optional<std::size_t> rf_slot_{};
    bool low_battery_{};
};

template <typename Setting, std::uint16_t Address, std::uint32_t Magic> struct TopSettingsCodec {
    using Value = Setting;
    using Record = std::array<std::uint8_t, 64>;
    static constexpr auto base_address = Address;
    static constexpr bool overwrite_invalid = true;
    using Status = firmware::SettingsStatus;
    struct Decoded {
        std::uint32_t generation{};
        Value setting{};
        Status status{Status::invalid};
        [[nodiscard]] constexpr bool valid() const noexcept { return status == Status::ready; }
    };

    static constexpr bool valid(const Value& setting) noexcept {
        if constexpr (std::is_same_v<Value, BatterySetup>) {
            return setting.full >= 20 && setting.full <= BatterySetup::limit &&
                   setting.warning < setting.full;
        }
        return true;
    }
    static constexpr const Value& value(const Decoded& decoded) noexcept { return decoded.setting; }
    static constexpr Record encode(const Value& setting, const std::uint32_t generation) noexcept {
        Record record{};
        storage::detail::Writer out{record};
        out.word(Magic);
        out.word(generation);
        if constexpr (std::is_same_v<Value, BatterySetup>) {
            out.field(setting.warning);
            out.field(setting.full);
        } else {
            out.word(setting);
        }
        storage::detail::Writer crc{std::span{record}.last(4)};
        crc.word(storage::crc32(std::span{record}.first(record.size() - 4)));
        return record;
    }
    static constexpr Decoded decode(const Record& record) noexcept {
        Decoded decoded{};
        if (std::ranges::all_of(record, [](auto byte) { return byte == 0xFF; })) {
            decoded.status = Status::empty;
            return decoded;
        }
        storage::detail::Reader in{record};
        std::uint32_t magic{}, checksum{};
        in.word(magic);
        storage::detail::Reader crc{std::span{record}.last(4)};
        crc.word(checksum);
        if (magic != Magic || checksum != storage::crc32(std::span{record}.first(record.size() - 4))) {
            return decoded;
        }
        in.word(decoded.generation);
        if constexpr (std::is_same_v<Value, BatterySetup>) {
            in.field(decoded.setting.warning);
            in.field(decoded.setting.full);
        } else {
            in.word(decoded.setting);
        }
        if (valid(decoded.setting)) decoded.status = Status::ready;
        return decoded;
    }
};

// Separate journals below bind history (1408) and the model reset area.
using OperationCodec = TopSettingsCodec<std::uint32_t, 1152, 0x31504F58>; // XOP1
using BatteryCodec = TopSettingsCodec<BatterySetup, 1280, 0x31544258>;    // XBT1

} // namespace coretx::x9e
