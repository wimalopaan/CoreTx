// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/radio/crsf_sensor_catalog.hpp"

#include <bit>
#include <string_view>

namespace coretx::crsf {

namespace sensor_detail {
enum class Unit : std::uint8_t {
    none, volt, amp, mah, percent, degrees, metre, mps, kmh, celsius, rpm, mw, dbm, db,
    mhz, pascal, milligauss, dps, g, micros, millis, fps
};
enum class Encoding : std::uint8_t {
    plain, gps_altitude, battery, remaining, baro_altitude, packed_vario, negative,
    rf_power, rf_rate, angle, gyro, acceleration, magnetic, pit, pit_control, pit_switch
};
struct Field {
    const char* name;
    std::uint8_t offset;
    std::int8_t width;
    Unit unit{Unit::none};
    std::uint8_t digits{};
    Encoding encoding{Encoding::plain};

    [[nodiscard]] constexpr unsigned bytes() const noexcept {
        return static_cast<unsigned>(width < 0 ? -width : width);
    }
};
using enum Unit;
using enum Encoding;
inline constexpr Field gps_fields[] = {
    {"Lat", 0, -4, degrees, 7}, {"Lon", 4, -4, degrees, 7}, {"Speed", 8, 2, kmh, 1},
    {"Heading", 10, 2, degrees, 2}, {"Alt", 12, 2, metre, 0, gps_altitude}, {"Sats", 14, 1}};
inline constexpr Field home_fields[] = {
    gps_fields[0], gps_fields[1], {"Alt", 8, 2, metre, 0, gps_altitude}};
inline constexpr Field time_fields[] = {
    {"Year", 0, -2}, {"Month", 2, 1}, {"Day", 3, 1}, {"Hour", 4, 1},
    {"Min", 5, 1}, {"Sec", 6, 1}, {"Millis", 7, 2, millis}};
inline constexpr Field gps_extended_fields[] = {
    {"Fix", 0, 1}, {"North", 1, -2, mps, 2}, {"East", 3, -2, mps, 2},
    {"Vertical", 5, -2, mps, 2}, {"Speed acc", 7, -2, mps, 2},
    {"Track acc", 9, -2, degrees, 1}, {"Ellipsoid", 11, -2, metre},
    {"Horiz acc", 13, -2, metre, 2}, {"Vert acc", 15, -2, metre, 2},
    {"HDOP", 18, 1, none, 1}, {"VDOP", 19, 1, none, 1}};
inline constexpr Field vario_fields[] = {{"Vertical", 0, -2, mps, 2}};
inline constexpr Field airspeed_fields[] = {{"Speed", 0, 2, kmh, 1}};
inline constexpr Field battery_fields[] = {
    {"Voltage", 0, -2, volt, 1, battery}, {"Current", 2, -2, amp, 1, battery},
    {"Used", 4, 3, mah, 0, battery}, {"Remaining", 7, 1, percent, 0, remaining}};
inline constexpr Field altitude_fields[] = {
    {"Altitude", 0, 2, metre, 1, baro_altitude}, {"Vertical", 2, -1, mps, 2, packed_vario}};
inline constexpr Field vtx_fields[] = {
    {"Power", 1, 1, dbm}, {"Frequency", 2, 2, mhz}, {"Pit", 4, 1, none, 0, pit},
    {"Pit control", 4, 1, none, 0, pit_control}, {"Pit switch", 4, 1, none, 0, pit_switch}};
inline constexpr Field barometer_fields[] = {
    {"Pressure", 0, -4, pascal}, {"Temp", 4, -4, celsius, 2}};
inline constexpr Field magnetometer_fields[] = {
    {"X", 0, -2, milligauss, 1, magnetic}, {"Y", 2, -2, milligauss, 1, magnetic},
    {"Z", 4, -2, milligauss, 1, magnetic}};
inline constexpr Field imu_fields[] = {
    {"Time", 0, 4, micros}, {"Gyro X", 4, -2, dps, 1, gyro}, {"Gyro Y", 6, -2, dps, 1, gyro},
    {"Gyro Z", 8, -2, dps, 1, gyro}, {"Accel X", 10, -2, g, 2, acceleration},
    {"Accel Y", 12, -2, g, 2, acceleration}, {"Accel Z", 14, -2, g, 2, acceleration},
    {"Gyro temp", 16, -2, celsius, 2}};
inline constexpr Field link_fields[] = {
    {"Up LQ", 2, 1, percent}, {"Up RSSI 1", 0, 1, dbm, 0, negative},
    {"Up RSSI 2", 1, 1, dbm, 0, negative}, {"Up SNR", 3, -1, db},
    {"Antenna", 4, 1}, {"RF profile", 5, 1}, {"RF power", 6, 1, mw, 0, rf_power},
    {"Down RSSI", 7, 1, dbm, 0, negative}, {"Down LQ", 8, 1, percent}, {"Down SNR", 9, -1, db}};
inline constexpr Field rx_fields[] = {
    {"LQ", 2, 1, percent}, {"RSSI 1", 0, 1, dbm, 0, negative}, {"RSSI", 1, 1, percent},
    {"SNR", 3, -1, db}, {"RF power", 4, 1, dbm},
    {"RSSI 2", 5, 1, dbm, 0, negative}, {"Antenna", 6, 1}};
inline constexpr Field tx_fields[] = {
    rx_fields[0], rx_fields[1], rx_fields[2], rx_fields[3], rx_fields[4],
    {"Rate", 5, 1, fps, 0, rf_rate}, {"RSSI 2", 6, 1, dbm, 0, negative}, {"Antenna", 7, 1}};
inline constexpr Field attitude_fields[] = {
    {"Pitch", 0, -2, degrees, 2, angle}, {"Roll", 2, -2, degrees, 2, angle},
    {"Yaw", 4, -2, degrees, 2, angle}};
inline constexpr Field fc_fields[] = {
    {"Airspeed", 0, -2}, {"Base mode", 2, 1}, {"Custom mode", 3, 4},
    {"Autopilot", 7, 1}, {"Firmware", 8, 1}};
inline constexpr Field race_fields[] = {{"Seat", 0, 1}, {"Lap", 1, 1}};

[[nodiscard]] constexpr std::span<const Field> fields(std::uint8_t type) noexcept {
    switch (type) {
    case CRSF_FRAMETYPE_GPS: return gps_fields;
    case CRSF_FRAMETYPE_GPS_TIME: return time_fields;
    case CRSF_FRAMETYPE_GPS_EXTENDED: return gps_extended_fields;
    case CRSF_FRAMETYPE_VARIO: return vario_fields;
    case CRSF_FRAMETYPE_BATTERY_SENSOR: return battery_fields;
    case CRSF_FRAMETYPE_BARO_ALTITUDE: return altitude_fields;
    case CRSF_FRAMETYPE_AIRSPEED: return airspeed_fields;
    case CRSF_FRAMETYPE_VTX_TELEMETRY: return vtx_fields;
    case CRSF_FRAMETYPE_BAROMETER: return barometer_fields;
    case CRSF_FRAMETYPE_MAGNETOMETER: return magnetometer_fields;
    case CRSF_FRAMETYPE_ACCEL_GYRO: return imu_fields;
    case CRSF_FRAMETYPE_LINK_STATISTICS:
    case CRSF_FRAMETYPE_LINK_STATISTICS_REPEATER: return link_fields;
    case CRSF_FRAMETYPE_LINK_STATISTICS_RX: return rx_fields;
    case CRSF_FRAMETYPE_LINK_STATISTICS_TX: return tx_fields;
    case CRSF_FRAMETYPE_ATTITUDE: return attitude_fields;
    case CRSF_FRAMETYPE_MAVLINK_FC: return fc_fields;
    case CRSF_FRAMETYPE_RACE_STATUS: return race_fields;
    case CRSF_FRAMETYPE_GPS_HOME: return home_fields;
    default: return {};
    }
}

[[nodiscard]] constexpr std::uint32_t read(std::span<const std::uint8_t> data,
                                           std::size_t offset, unsigned width) noexcept {
    std::uint32_t value{};
    for (unsigned i = 0; i < width; ++i) {
        value = (value << 8) | data[offset + i];
    }
    return value;
}

[[nodiscard]] constexpr std::int32_t signed_value(std::uint32_t raw, unsigned width) noexcept {
    const auto sign = std::uint32_t{1} << (width * 8 - 1);
    return std::bit_cast<std::int32_t>((raw ^ sign) - sign);
}

inline constexpr auto packed_vario_table = [] {
    std::array<std::uint16_t, 129> values{};
    std::int64_t exponential = 1'000'000;
    for (auto& value : values) {
        value = static_cast<std::uint16_t>((exponential - 1'000'000) / 10'000);
        exponential = (exponential * 1'026'341 + 500'000) / 1'000'000;
    }
    return values;
}();
} // namespace sensor_detail

struct SensorReading {
    std::string_view label{};
    sensor_detail::Unit unit{};
    std::uint32_t magnitude{};
    std::span<const std::uint8_t> text{};
    std::uint8_t digits{};
    std::uint8_t index{};
    bool negative{};
    bool valid{};
};

[[nodiscard]] constexpr SensorReading sensor_reading_label(telemetry::SensorId id,
                                                           std::size_t index) noexcept {
    const auto type = telemetry::group_type(id);
    switch (type) {
    case CRSF_FRAMETYPE_CELLS:
        if (telemetry::group_instance(id) < 128) {
            if (index < 2) {
                return {index == 0 ? "Sum" : "Min"};
            }
            return {.label = "Cell", .index = static_cast<std::uint8_t>(index - 1)};
        }
        return {.label = "Voltage", .index = static_cast<std::uint8_t>(index + 1)};
    case CRSF_FRAMETYPE_TEMP:
    case CRSF_FRAMETYPE_RPM:
        return {.label = type == CRSF_FRAMETYPE_TEMP ? "Temp" : "RPM",
                .index = static_cast<std::uint8_t>(index + 1)};
    case CRSF_FRAMETYPE_FLIGHT_MODE: return {"Mode"};
    case CRSF_FRAMETYPE_RACE_STATUS:
        if (index >= 2 && index < 5) {
            constexpr std::string_view labels[] = {"Lap time", "Split time", "Text"};
            return {labels[index - 2]};
        }
        break;
    }
    const auto fields = sensor_detail::fields(type);
    return index < fields.size() ? SensorReading{fields[index].name} : SensorReading{};
}

[[nodiscard]] constexpr const char* sensor_unit(sensor_detail::Unit unit) noexcept {
    using enum sensor_detail::Unit;
    constexpr const char* units[] = {
        "", "V", "A", "mAh", "%", "deg", "m", "m/s", "km/h", "C", "RPM", "mW",
        "dBm", "dB", "MHz", "Pa", "mG", "deg/s", "g", "us", "ms", "fps"};
    return units[static_cast<unsigned>(unit)];
}

[[nodiscard]] constexpr const char* sensor_name(telemetry::SensorId id) noexcept {
    switch (telemetry::group_type(id)) {
    case CRSF_FRAMETYPE_GPS: return "GPS";
    case CRSF_FRAMETYPE_GPS_TIME: return "GPS Time";
    case CRSF_FRAMETYPE_GPS_EXTENDED: return "GPS Ext";
    case CRSF_FRAMETYPE_VARIO: return "Vario";
    case CRSF_FRAMETYPE_BATTERY_SENSOR: return "Batt";
    case CRSF_FRAMETYPE_BARO_ALTITUDE: return "Alt/Vario";
    case CRSF_FRAMETYPE_AIRSPEED: return "Airspeed";
    case CRSF_FRAMETYPE_RPM: return "RPM";
    case CRSF_FRAMETYPE_TEMP: return "Temp";
    case CRSF_FRAMETYPE_CELLS: return telemetry::group_instance(id) < 128 ? "Cells" : "Volt";
    case CRSF_FRAMETYPE_VTX_TELEMETRY: return "VTX";
    case CRSF_FRAMETYPE_BAROMETER: return "Baro";
    case CRSF_FRAMETYPE_MAGNETOMETER: return "Mag";
    case CRSF_FRAMETYPE_ACCEL_GYRO: return "IMU";
    case CRSF_FRAMETYPE_LINK_STATISTICS: return "Link";
    case CRSF_FRAMETYPE_LINK_STATISTICS_REPEATER: return "Repeater";
    case CRSF_FRAMETYPE_LINK_STATISTICS_RX: return "Link RX";
    case CRSF_FRAMETYPE_LINK_STATISTICS_TX: return "Link TX";
    case CRSF_FRAMETYPE_ATTITUDE: return "Attitude";
    case CRSF_FRAMETYPE_MAVLINK_FC: return "FC";
    case CRSF_FRAMETYPE_FLIGHT_MODE: return "Mode";
    case CRSF_FRAMETYPE_RACE_STATUS: return "Race";
    case CRSF_FRAMETYPE_GPS_HOME: return "Home";
    default: return "?";
    }
}

[[nodiscard]] constexpr std::size_t sensor_reading_count(telemetry::SensorId id,
                                                        std::size_t size) noexcept {
    if (size == 0) {
        return 0;
    }
    switch (telemetry::group_type(id)) {
    case CRSF_FRAMETYPE_CELLS:
        return (size - 1) / 2 + (telemetry::group_instance(id) < 128 ? 2 : 0);
    case CRSF_FRAMETYPE_TEMP: return (size - 1) / 2;
    case CRSF_FRAMETYPE_RPM: return (size - 1) / 3;
    case CRSF_FRAMETYPE_FLIGHT_MODE: return 1;
    case CRSF_FRAMETYPE_RACE_STATUS: return 5;
    default:
        const auto fields = sensor_detail::fields(telemetry::group_type(id));
        std::size_t count = fields.size();
        while (count != 0 && fields[count - 1].offset + fields[count - 1].bytes() > size) {
            --count;
        }
        return count;
    }
}

[[nodiscard]] constexpr SensorReading sensor_reading(telemetry::SensorId id,
                                                     std::span<const std::uint8_t> data,
                                                     std::size_t index) noexcept {
    using namespace sensor_detail;
    const auto type = telemetry::group_type(id);
    auto result = sensor_reading_label(id, index);
    if (data.empty() || index >= sensor_reading_count(id, data.size())) {
        return result;
    }
    const auto number = [&](std::int32_t value) {
        result.negative = value < 0;
        const auto raw = static_cast<std::uint32_t>(value);
        result.magnitude = value < 0 ? 0U - raw : raw;
    };
    result.valid = true;
    if (type == CRSF_FRAMETYPE_FLIGHT_MODE) {
        result.text = data.first(data.size() - 1);
        result.valid = !result.text.empty();
    } else if (type == CRSF_FRAMETYPE_RACE_STATUS && index >= 2) {
        result.text = data.subspan(2 + (index - 2) * 15, index == 4 ? 20 : 15);
    } else if (type == CRSF_FRAMETYPE_CELLS) {
        const bool cells = telemetry::group_instance(id) < 128;
        result.unit = volt;
        result.digits = 3;
        if (cells && index < 2) {
            std::uint32_t total{}, minimum = 0xFFFF;
            for (std::size_t offset = 1; offset + 1 < data.size(); offset += 2) {
                const auto mv = read(data, offset, 2);
                result.valid &= mv != 0xFFFF;
                total += mv;
                minimum = std::min(minimum, mv);
            }
            result.magnitude = index == 0 ? total : minimum;
        } else {
            const auto value_index = index - (cells ? 2 : 0);
            result.magnitude = read(data, 1 + value_index * 2, 2);
            result.valid = result.magnitude != 0xFFFF;
        }
    } else if (type == CRSF_FRAMETYPE_RPM || type == CRSF_FRAMETYPE_TEMP) {
        const bool temperature = type == CRSF_FRAMETYPE_TEMP;
        const unsigned width = temperature ? 2 : 3;
        result.unit = temperature ? celsius : rpm;
        result.digits = temperature ? 1 : 0;
        number(signed_value(read(data, 1 + index * width, width), width));
    } else {
        const auto& field = fields(type)[index];
        result.unit = field.unit;
        result.digits = field.digits;
        const auto width = field.bytes();
        const auto raw = read(data, field.offset, width);
        const auto value = field.width < 0 ? signed_value(raw, width) : static_cast<std::int32_t>(raw);
        switch (field.encoding) {
        case plain:
            if (field.width < 0) {
                number(value);
            } else {
                result.magnitude = raw;
            }
            break;
        case gps_altitude: number(value - 1000); break;
        case battery:
            result.valid = raw != (width == 3 ? 0xFFFFFFU : 0xFFFFU);
            number(value);
            break;
        case remaining: result.magnitude = raw; result.valid = raw <= 100; break;
        case baro_altitude:
            result.valid = raw != 0xFFFF;
            number((raw & 0x8000) ? (value & 0x7FFF) * 10 : value - 10'000);
            break;
        case packed_vario:
            result.negative = value < 0;
            result.magnitude = packed_vario_table[static_cast<unsigned>(value < 0 ? -value : value)];
            break;
        case negative:
            result.negative = raw != 0;
            result.magnitude = raw;
            result.valid = !((type == CRSF_FRAMETYPE_LINK_STATISTICS_RX ||
                              type == CRSF_FRAMETYPE_LINK_STATISTICS_TX) &&
                             field.offset >= 5 && raw == 0);
            break;
        case rf_power: {
            constexpr std::uint16_t power[] = {0, 10, 25, 100, 500, 1000, 2000, 250, 50};
            result.valid = raw < std::size(power);
            result.magnitude = result.valid ? power[raw] : 0;
            break;
        }
        case rf_rate: result.magnitude = raw * 10; break;
        case angle: result.valid = value >= -31416 && value <= 31416; number(value * 57296 / 100000); break;
        case gyro: number(value * 20000 / 32767); break;
        case acceleration: number(value * 1600 / 32767); break;
        case magnetic: number(value * 10 / 3); break;
        case pit: result.magnitude = raw & 1; break;
        case pit_control: result.magnitude = (raw >> 1) & 3; break;
        case pit_switch: result.magnitude = (raw >> 3) & 15; break;
        }
    }
    return result;
}

} // namespace coretx::crsf
