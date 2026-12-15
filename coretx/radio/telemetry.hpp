// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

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
    cell_voltage_minimum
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

struct Key {
    Source source{};
    Quantity quantity{};
    std::uint8_t instance{};
    constexpr bool operator==(const Key&) const noexcept = default;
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
             key.quantity == Quantity::cell_voltage_sum || key.quantity == Quantity::cell_voltage_minimum))
               ? crsf_battery_freshness
               : freshness(key.source);
}

struct Entry {
    std::int32_t value{};
    TimestampUs updated_at{};
    Key key{};
    bool valid{};

    [[nodiscard]] constexpr bool fresh(const TimestampUs now) const noexcept {
        return valid && ((now - updated_at) < freshness(key));
    }
};

template <std::size_t Capacity> class FixedPool {
  public:
    static_assert(Capacity > 0 && Capacity <= 255);
    inline static constexpr std::size_t capacity = Capacity;

    constexpr void publish(const Key key, const std::int32_t value,
                           const TimestampUs sampled_at) noexcept {
        for (auto& entry : mutable_entries()) {
            if (entry.key == key) {
                // Re-reading a decoder snapshot must not rejuvenate an expired sample.
                if (entry.updated_at != sampled_at) {
                    entry.valid = true;
                }
                entry.value = value;
                entry.updated_at = sampled_at;
                return;
            }
        }
        if (size_ == capacity) {
            full_ = true;
            return;
        }
        values_[size_++] = {value, sampled_at, key, true};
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
