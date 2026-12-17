// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/features.hpp"
#include "coretx/radio/crsf_protocol.hpp"
#include "coretx/radio/telemetry.hpp"

#include <algorithm>

namespace coretx::crsf {

namespace sensor_detail {
// The format stays on the wire in the catalog. Decode only the few readings being drawn.
[[nodiscard]] constexpr std::size_t payload_size(std::uint8_t type, std::size_t size) noexcept {
    const auto fixed = [size](std::size_t required) { return size >= required ? required : 0; };
    const auto optional = [size](std::size_t required, std::size_t maximum) {
        return size >= required ? std::min(size, maximum) : 0;
    };
    switch (type) {
    case CRSF_FRAMETYPE_GPS: return fixed(15);
    case CRSF_FRAMETYPE_GPS_TIME: return fixed(9);
    case CRSF_FRAMETYPE_GPS_EXTENDED: return optional(17, 20);
    case CRSF_FRAMETYPE_VARIO:
    case CRSF_FRAMETYPE_AIRSPEED: return fixed(2);
    case CRSF_FRAMETYPE_BATTERY_SENSOR: return optional(8, 9);
    case CRSF_FRAMETYPE_BARO_ALTITUDE: return optional(2, 3);
    case CRSF_FRAMETYPE_RPM: return size >= 4 && size <= 58 && (size - 1) % 3 == 0 ? size : 0;
    case CRSF_FRAMETYPE_TEMP: return size >= 3 && size <= 41 && (size - 1) % 2 == 0 ? size : 0;
    case CRSF_FRAMETYPE_CELLS: return size >= 3 && size <= 59 && (size - 1) % 2 == 0 ? size : 0;
    case CRSF_FRAMETYPE_VTX_TELEMETRY: return fixed(5);
    case CRSF_FRAMETYPE_BAROMETER: return fixed(8);
    case CRSF_FRAMETYPE_MAGNETOMETER:
    case CRSF_FRAMETYPE_ATTITUDE: return fixed(6);
    case CRSF_FRAMETYPE_ACCEL_GYRO: return fixed(18);
    case CRSF_FRAMETYPE_LINK_STATISTICS:
    case CRSF_FRAMETYPE_LINK_STATISTICS_REPEATER:
    case CRSF_FRAMETYPE_GPS_HOME: return fixed(10);
    case CRSF_FRAMETYPE_LINK_STATISTICS_RX: return optional(5, 7);
    case CRSF_FRAMETYPE_LINK_STATISTICS_TX: return optional(6, 8);
    case CRSF_FRAMETYPE_MAVLINK_FC: return fixed(9);
    case CRSF_FRAMETYPE_FLIGHT_MODE: return size;
    case CRSF_FRAMETYPE_RACE_STATUS: return fixed(52);
    default: return 0;
    }
}

[[nodiscard]] constexpr bool has_source(std::uint8_t type) noexcept {
    return type == CRSF_FRAMETYPE_RPM || type == CRSF_FRAMETYPE_TEMP ||
           type == CRSF_FRAMETYPE_CELLS || type == CRSF_FRAMETYPE_VTX_TELEMETRY ||
           type == CRSF_FRAMETYPE_BATTERY_SENSOR;
}
} // namespace sensor_detail

class SensorCatalog {
  public:
    struct Group {
        TimestampUs updated_at{};
        telemetry::SensorId id{};
        std::uint16_t offset{};
        std::uint8_t size{};
        bool valid{};

        [[nodiscard]] constexpr bool fresh(TimestampUs now) const noexcept {
            const auto type = telemetry::group_type(id);
            const bool link = type == CRSF_FRAMETYPE_LINK_STATISTICS ||
                              type == CRSF_FRAMETYPE_LINK_STATISTICS_REPEATER ||
                              type == CRSF_FRAMETYPE_LINK_STATISTICS_RX ||
                              type == CRSF_FRAMETYPE_LINK_STATISTICS_TX;
            return valid && now - updated_at < (link ? telemetry::freshness(telemetry::Source::crsf)
                                                    : telemetry::crsf_battery_freshness);
        }
    };

    constexpr void observe(std::uint8_t link, std::uint8_t type,
                           std::span<const std::uint8_t> payload, TimestampUs now) noexcept {
        const auto accepted = sensor_detail::payload_size(type, payload.size());
        if (accepted == 0) {
            return;
        }
        payload = payload.first(accepted);
        if (type == CRSF_FRAMETYPE_FLIGHT_MODE) {
            const auto end = std::find(payload.begin(), payload.end(), 0);
            if (end == payload.end()) {
                return;
            }
            payload = payload.first(static_cast<std::size_t>(end - payload.begin()) + 1);
        }
        const std::uint8_t instance = type == CRSF_FRAMETYPE_BATTERY_SENSOR
            ? (accepted == 9 ? payload[8] : 0)
            : (sensor_detail::has_source(type) ? payload.front() : 0);
        const auto id = telemetry::crsf_group_id(link, type, instance);
        std::size_t index = 0;
        while (index < count_ && groups_[index].id != id) {
            ++index;
        }
        const bool exists = index < count_;
        const std::size_t previous = exists ? groups_[index].size : 0U;
        const auto size = payload.size();
        if ((!exists && count_ == groups_.size()) || used_ - previous + size > bytes_.size()) {
            full_ = true;
            return;
        }
        const auto offset = exists ? groups_[index].offset : used_;
        if (exists && size != previous) {
            const auto last = bytes_.data() + used_;
            const auto old_end = bytes_.data() + offset + previous;
            const auto new_end = bytes_.data() + offset + size;
            if (size > previous) {
                std::copy_backward(old_end, last, last + (size - previous));
            } else {
                std::copy(old_end, last, new_end);
            }
            for (auto i = index + 1; i < count_; ++i) {
                groups_[i].offset = static_cast<std::uint16_t>(groups_[i].offset - previous + size);
            }
        }
        std::copy(payload.begin(), payload.end(), bytes_.begin() + offset);
        groups_[index] = {now, id, offset, static_cast<std::uint8_t>(size), true};
        used_ = static_cast<std::uint16_t>(used_ - previous + size);
        count_ += !exists;
    }

    constexpr void invalidate(std::uint8_t link) noexcept {
        for (std::size_t i = 0; i < count_; ++i) {
            if (telemetry::group_link(groups_[i].id) == link) {
                groups_[i].valid = false;
            }
        }
    }
    constexpr void clear() noexcept {
        count_ = 0;
        used_ = 0;
        full_ = false;
    }
    [[nodiscard]] constexpr bool full() const noexcept { return full_; }
    [[nodiscard]] constexpr std::span<const Group> groups() const noexcept {
        return std::span{groups_}.first(count_);
    }
    [[nodiscard]] constexpr const Group* find(telemetry::SensorId id) const noexcept {
        for (const auto& group : groups()) {
            if (group.id == id) {
                return &group;
            }
        }
        return nullptr;
    }
    [[nodiscard]] constexpr auto payload(const Group& group) const noexcept {
        return std::span<const std::uint8_t>{bytes_}.subspan(group.offset, group.size);
    }

  private:
    static constexpr bool wide_budget = firmware::features::t12 || firmware::features::pocket;
    std::array<Group, firmware::features::x9e ? 128 : wide_budget ? 64 : 40> groups_{};
    std::array<std::uint8_t, firmware::features::x9e ? 3072 : wide_budget ? 1536 : 720> bytes_{};
    std::uint16_t used_{};
    std::uint8_t count_{};
    bool full_{};
};

} // namespace coretx::crsf
