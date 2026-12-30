// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/features.hpp"
#include "coretx/utility/time.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace coretx::telemetry {

#if defined(CORETX_MULTI_CRSF) && CORETX_MULTI_CRSF
enum class Source : std::uint16_t {
#else
enum class Source : std::uint8_t {
#endif
    local, afhds2a, crsf,
#if (defined(CORETX_X9E) && CORETX_X9E) || (defined(CORETX_MULTI_CRSF) && CORETX_MULTI_CRSF)
    crsf2, crsf3,
#endif
};

#if defined(CORETX_MULTI_CRSF) && CORETX_MULTI_CRSF
inline constexpr std::size_t crsf_link_limit = 256;
inline constexpr std::size_t crsf_source_count = crsf_link_limit;
#elif defined(CORETX_X9E) && CORETX_X9E
inline constexpr std::size_t crsf_link_limit = 1;
inline constexpr std::size_t crsf_source_count = 3;
#else
inline constexpr std::size_t crsf_link_limit = 1;
inline constexpr std::size_t crsf_source_count = crsf_link_limit;
#endif

// Link indices below crsf_source_count map to distinct sources, including legacy X9E keys.
[[nodiscard]] constexpr Source crsf_source(const std::uint8_t link) noexcept {
    return static_cast<Source>(static_cast<std::uint16_t>(Source::crsf) + link);
}
enum class Quantity : std::uint8_t {
    transmitter_voltage,
    receiver_voltage,
    flight_battery_voltage,
    current,
    consumption,
    temperature,
    rpm,
    rssi,
    snr,
    link_quality,
    receiver_error,
    cell_voltage_sum,
    cell_voltage_minimum,
    battery_remaining
};
enum class Unit : std::uint8_t {
    millivolt,
    milliamp,
    milliamp_hour,
    decicelsius,
    rpm,
    dbm,
    db,
    percent,
    unknown
};

inline constexpr std::uint8_t afhds_no_type = 0xFF; // AFHDS telemetry terminator.

struct Key {
    Source source{};
    Quantity quantity{};
    std::uint8_t instance{};
    std::uint8_t afhds_type{afhds_no_type};
    constexpr bool operator==(const Key&) const noexcept = default;
};

// Stable across profiles. Group IDs use a separate namespace within the stored 24 bits.
using SensorId = std::uint32_t;
inline constexpr SensorId crsf_group_bit = 0x800000;
inline constexpr SensorId crsf_field_tag = 0xC00000;
inline constexpr SensorId afhds_sensor_tag = 0x400000;
[[nodiscard]] constexpr bool is_afhds_sensor(const SensorId id) noexcept {
    return (id & 0xFFFF0000U) == afhds_sensor_tag;
}
[[nodiscard]] constexpr std::uint8_t afhds_sensor_type(const SensorId id) noexcept {
    return static_cast<std::uint8_t>(id >> 8);
}
inline constexpr std::size_t crsf_field_link_limit = 8;
[[nodiscard]] constexpr SensorId crsf_group_id(std::uint8_t link, std::uint8_t type,
                                                std::uint8_t instance) noexcept {
    return crsf_group_bit | (SensorId{link} << 14) | (SensorId{type} << 8) | instance;
}
[[nodiscard]] constexpr bool is_crsf_group(SensorId id) noexcept {
    return (id & crsf_field_tag) == crsf_group_bit;
}
[[nodiscard]] constexpr std::uint8_t group_link(SensorId id) noexcept {
    return static_cast<std::uint8_t>(id >> 14);
}
[[nodiscard]] constexpr std::uint8_t group_type(SensorId id) noexcept {
    return static_cast<std::uint8_t>((id >> 8) & 0x3F);
}
[[nodiscard]] constexpr std::uint8_t group_instance(SensorId id) noexcept {
    return static_cast<std::uint8_t>(id);
}
[[nodiscard]] constexpr bool is_crsf_field(SensorId id) noexcept {
    return (id & crsf_field_tag) == crsf_field_tag;
}
// Field pins use the spare group tag: 3 bits link, 6 type, 8 instance, 5 field.
[[nodiscard]] constexpr SensorId crsf_field_id(SensorId group, std::size_t field) noexcept {
    return crsf_field_tag | (SensorId{group_link(group)} << 19) |
           (SensorId{group_type(group)} << 13) | (SensorId{group_instance(group)} << 5) |
           static_cast<SensorId>(field);
}
[[nodiscard]] constexpr SensorId crsf_field_group(SensorId pin) noexcept {
    return crsf_group_id(static_cast<std::uint8_t>((pin >> 19) & 7U),
                         static_cast<std::uint8_t>((pin >> 13) & 0x3FU),
                         static_cast<std::uint8_t>(pin >> 5));
}
[[nodiscard]] constexpr std::size_t crsf_field_index(SensorId pin) noexcept {
    return pin & 31U;
}
[[nodiscard]] constexpr SensorId sensor_id(const Key key) noexcept {
    if (key.source == Source::afhds2a && key.afhds_type != afhds_no_type) {
        return afhds_sensor_tag | (static_cast<SensorId>(key.afhds_type) << 8) | key.instance;
    }
    return 1 + ((static_cast<SensorId>(key.source) << 12) |
                (static_cast<SensorId>(key.quantity) << 8) | key.instance);
}
[[nodiscard]] constexpr std::uint16_t sensor_source(const SensorId id) noexcept {
    return static_cast<std::uint16_t>((id - 1) >> 12);
}
[[nodiscard]] constexpr Quantity sensor_quantity(const SensorId id) noexcept {
    return static_cast<Quantity>(((id - 1) >> 8) & 15U);
}

inline constexpr std::size_t dashboard_rows = 6;
inline constexpr int dashboard_columns = firmware::features::x9e ? 2 : 1;
inline constexpr std::size_t legacy_dashboard_pin_capacity = 4;
inline constexpr std::size_t dashboard_pin_capacity = firmware::features::minimal_sender_ui
    ? legacy_dashboard_pin_capacity : dashboard_rows * dashboard_columns;

struct DashboardSettings {
    bool enabled{};
    std::array<SensorId, dashboard_pin_capacity> pins{};
    constexpr bool operator==(const DashboardSettings&) const noexcept = default;
};

[[nodiscard]] constexpr Unit unit(const Quantity quantity) noexcept {
    switch (quantity) {
    case Quantity::transmitter_voltage:
    case Quantity::receiver_voltage:
    case Quantity::flight_battery_voltage:
    case Quantity::cell_voltage_sum:
    case Quantity::cell_voltage_minimum:
        return Unit::millivolt;
    case Quantity::current:
        return Unit::milliamp;
    case Quantity::consumption:
        return Unit::milliamp_hour;
    case Quantity::temperature:
        return Unit::decicelsius;
    case Quantity::rpm:
        return Unit::rpm;
    case Quantity::rssi:
        return Unit::dbm;
    case Quantity::snr:
        return Unit::db;
    case Quantity::link_quality:
    case Quantity::receiver_error:
    case Quantity::battery_remaining:
        return Unit::percent;
    }
    return Unit::unknown;
}

[[nodiscard]] constexpr DurationUs freshness(const Source source) noexcept {
    return DurationUs{source == Source::local ? 500'000U : 2'000'000U};
}

inline constexpr DurationUs crsf_battery_freshness{5'000'000};

[[nodiscard]] constexpr DurationUs freshness(const Key key) noexcept {
    return (key.source >= crsf_source(0) && key.source <= crsf_source(crsf_source_count - 1) &&
            (key.quantity == Quantity::flight_battery_voltage ||
             key.quantity == Quantity::current || key.quantity == Quantity::consumption ||
             key.quantity == Quantity::battery_remaining ||
             key.quantity == Quantity::cell_voltage_sum || key.quantity == Quantity::cell_voltage_minimum))
               ? crsf_battery_freshness
               : freshness(key.source);
}

struct Entry {
    std::int32_t value{};
    TimestampUs updated_at{};
    Key key{};
    bool valid{};
    bool overview{};

    [[nodiscard]] constexpr bool fresh(const TimestampUs now) const noexcept {
        return valid && ((now - updated_at) < freshness(key));
    }
};

template <std::size_t Capacity> class FixedPool {
  public:
    static_assert(Capacity > 0 && Capacity <= 255);
    inline static constexpr std::size_t capacity = Capacity;

    constexpr void publish(const Key key, const std::int32_t value,
                           const TimestampUs sampled_at, const bool overview = true) noexcept {
        for (auto& entry : mutable_entries()) {
            if (entry.key == key) {
                // Re-reading a decoder snapshot must not rejuvenate an expired sample.
                if (entry.updated_at != sampled_at) {
                    entry.valid = true;
                }
                entry.value = value;
                entry.updated_at = sampled_at;
                entry.overview |= overview;
                return;
            }
        }
        if (size_ == capacity) {
            full_ = true;
            return;
        }
        values_[size_++] = {value, sampled_at, key, true, overview};
    }

    constexpr void service(const TimestampUs now) noexcept {
        for (auto& entry : mutable_entries()) {
            if (!entry.fresh(now)) {
                entry.valid = false;
            }
        }
    }

    constexpr void invalidate(const Key key) noexcept {
        for (auto& entry : mutable_entries()) {
            if (entry.key == key) {
                entry.valid = false;
            }
        }
    }

    constexpr void clear(const Source source) noexcept {
        std::uint8_t remaining{};
        for (const auto& entry : entries()) {
            if (entry.key.source != source) {
                values_[remaining++] = entry;
            }
        }
        if (remaining < size_) {
            full_ = false;
        }
        size_ = remaining;
    }

    [[nodiscard]] constexpr std::span<const Entry> entries() const noexcept {
        return {values_.data(), size_};
    }
    [[nodiscard]] constexpr const Entry* find(const Key key) const noexcept {
        for (const auto& entry : entries()) {
            if (entry.key == key) {
                return &entry;
            }
        }
        return nullptr;
    }
    [[nodiscard]] constexpr bool full() const noexcept { return full_; }
    constexpr void mark_full() noexcept { full_ = true; }

  private:
    [[nodiscard]] constexpr std::span<Entry> mutable_entries() noexcept {
        return {values_.data(), size_};
    }

    std::array<Entry, capacity> values_{};
    std::uint8_t size_{};
    bool full_{};
};

#if defined(CORETX_X9E) && CORETX_X9E
using Pool = FixedPool<24>;
#else
using Pool = FixedPool<16>;
#endif

inline constexpr Key transmitter_battery{Source::local, Quantity::transmitter_voltage};

} // namespace coretx::telemetry
