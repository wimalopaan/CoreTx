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
                                 const std::uint8_t rx_instance = 0
#if (defined(CORETX_X9E) && CORETX_X9E) || (defined(CORETX_MULTI_CRSF) && CORETX_MULTI_CRSF)
                                 , const telemetry::Source source = telemetry::Source::crsf
#endif
                                 ) noexcept {
    using enum telemetry::Quantity;
    using telemetry::Source;
#if (!defined(CORETX_X9E) || !CORETX_X9E) && (!defined(CORETX_MULTI_CRSF) || !CORETX_MULTI_CRSF)
    constexpr auto source = Source::crsf;
#endif
    const auto& battery = decoder.battery();
    const telemetry::Key voltage{source, flight_battery_voltage, battery.instance};
    if (decoder.battery_fresh(now)) {
        pool.publish(voltage, std::int32_t{battery.decivolts} * 100, battery.updated_at);
    } else {
        pool.invalidate(voltage);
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

} // namespace coretx::firmware
