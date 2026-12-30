// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/radio/afhds2a.hpp"
#include "coretx/radio/crsf.hpp"
#include "coretx/radio/telemetry.hpp"

namespace coretx::firmware {

constexpr telemetry::Quantity crsf_voltage_quantity(const RxVoltageSource source) noexcept {
    if constexpr (features::crsf_cells) {
        if (source == RxVoltageSource::cells_sum) {
            return telemetry::Quantity::cell_voltage_sum;
        }
        if (source == RxVoltageSource::cells_minimum) {
            return telemetry::Quantity::cell_voltage_minimum;
        }
    }
    return telemetry::Quantity::flight_battery_voltage;
}

template <std::size_t Capacity>
constexpr void publish_telemetry(const crsf::Telemetry& decoder, telemetry::FixedPool<Capacity>& pool,
                                 const TimestampUs now,
                                 const RxVoltageSource rx_source = RxVoltageSource::automatic,
                                 const std::uint8_t rx_instance = 0,
                                 const telemetry::Source source = telemetry::Source::crsf) noexcept {
    using enum telemetry::Quantity;
    const auto& battery = decoder.battery();
    const telemetry::Key voltage{source, flight_battery_voltage, battery.instance};
    if (decoder.battery_fresh(now)) {
        pool.publish(voltage, std::int32_t{battery.decivolts} * 100, battery.updated_at);
    } else {
        pool.invalidate(voltage);
    }
    if constexpr (features::crsf_basic_battery_details) {
        for (const auto& sample : decoder.batteries()) {
            if (!sample.received || now - sample.updated_at >= telemetry::crsf_battery_freshness) {
                continue;
            }
            const auto publish = [&](const telemetry::Quantity quantity, const std::int32_t value,
                                     const bool valid) {
                const telemetry::Key key{source, quantity, sample.instance};
                if (valid) {
                    pool.publish(key, value, sample.updated_at);
                } else {
                    pool.invalidate(key);
                }
            };
            if (sample.instance != battery.instance) {
                const telemetry::Key key{source, flight_battery_voltage, sample.instance};
                if (sample.decivolts != 0xFFFF) {
                    pool.publish(key, std::int32_t{sample.decivolts} * 100, sample.updated_at,
                                 false);
                } else {
                    pool.invalidate(key);
                }
            }
            publish(current, std::int32_t{sample.deciamps} * 100, sample.deciamps != 0xFFFF);
            publish(consumption, static_cast<std::int32_t>(sample.consumption),
                    sample.consumption != 0xFFFFFF);
            publish(battery_remaining, sample.remaining, sample.remaining <= 100);
        }
    }
    if constexpr (features::crsf_cells) {
        if (rx_source == RxVoltageSource::cells_sum || rx_source == RxVoltageSource::cells_minimum) {
            const telemetry::Key key{source, crsf_voltage_quantity(rx_source), rx_instance};
            const auto& cells = decoder.cells();
            if (decoder.cells_fresh(now) && cells.instance == rx_instance) {
                pool.publish(key, rx_source == RxVoltageSource::cells_sum ? cells.total_mv
                                                                         : cells.lowest_mv,
                             cells.updated_at);
            } else {
                pool.invalidate(key);
            }
        }
    }
    if (!decoder.fresh(now)) {
        pool.invalidate({source, rssi, 1});
        pool.invalidate({source, rssi, 2});
        pool.invalidate({source, snr});
        pool.invalidate({source, link_quality});
        return;
    }
    const auto& link = decoder.link();
    const auto sampled_at = decoder.updated_at();
    pool.publish({source, rssi, 1}, link.rssi1_dbm, sampled_at);
    pool.publish({source, rssi, 2}, link.rssi2_dbm, sampled_at);
    pool.publish({source, snr}, link.snr_db, sampled_at);
    pool.publish({source, link_quality}, link.quality, sampled_at);
}

template <std::size_t Capacity>
constexpr void publish_telemetry(const afhds2a::ReceiverTelemetry& reading,
                                 telemetry::FixedPool<Capacity>& pool) noexcept {
    if (reading.received) {
        pool.publish({telemetry::Source::afhds2a, telemetry::Quantity::receiver_error},
                     reading.error_percent, reading.updated_at);
    } else {
        pool.invalidate({telemetry::Source::afhds2a, telemetry::Quantity::receiver_error});
    }
    const auto& voltage = reading.voltage;
    const telemetry::Key key{telemetry::Source::afhds2a, telemetry::Quantity::receiver_voltage,
                             voltage.instance};
    if (voltage.received) {
        pool.publish(key, std::int32_t{voltage.centivolts} * 10, voltage.updated_at);
    } else {
        pool.invalidate(key);
    }
}

template <std::size_t Capacity>
constexpr void publish_telemetry(const afhds2a::Session& session,
                                 telemetry::FixedPool<Capacity>& pool) noexcept {
    publish_telemetry(session.telemetry(), pool);
    for (const auto& sensor : session.sensors()) {
        using enum telemetry::Quantity;
        const auto quantity = sensor.type == 0x00
                                  ? (sensor.instance == 0 ? receiver_voltage : flight_battery_voltage)
                              : sensor.type == 0x01 ? temperature
                              : sensor.type == 0x03 ? flight_battery_voltage
                              : sensor.type == 0x05 ? current : rpm;
        pool.publish({telemetry::Source::afhds2a, quantity, sensor.instance, sensor.type},
                     sensor.value, sensor.updated_at);
    }
    if (session.sensors_full()) pool.mark_full();
}

} // namespace coretx::firmware
