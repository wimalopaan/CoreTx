// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/telemetry_adapters.hpp"
#include "boards/common/dashboard.hpp"
#include "boards/common/telemetry_dashboard.hpp"
#include "coretx/storage/storage.hpp"
#include "tests/renderers/telemetry.hpp"

#include <cstdio>
#include <limits>

namespace {
namespace tm = coretx::telemetry;
namespace fw = coretx::firmware;
using coretx::TimestampUs;

constexpr bool sources_and_capacity() {
    tm::Pool pool{};
    const tm::Key local{tm::Source::local, tm::Quantity::temperature, 1};
    const tm::Key remote{tm::Source::afhds2a, tm::Quantity::temperature, 1};
    pool.publish(local, 250, TimestampUs{1});
    pool.publish(remote, 300, TimestampUs{2});
    for (std::uint8_t i{2}; i < 16; ++i) {
        pool.publish({tm::Source::crsf, tm::Quantity::temperature, i}, i, TimestampUs{3});
    }
    pool.publish(local, 260, TimestampUs{4});
    if ((pool.entries().size() != 16) || pool.full() || (pool.find(local)->value != 260) ||
        (pool.find(remote)->value != 300)) {
        return false;
    }
    const tm::Key overflow{tm::Source::local, tm::Quantity::rpm};
    pool.publish(overflow, 1000, TimestampUs{5});
    if (!pool.full() || pool.find(overflow) || (pool.find(remote)->value != 300)) {
        return false;
    }
    coretx::ui::Framebuffer display{};
    coretx::ui::Framebuffer expected{};
    fw::render_telemetry(pool, display, TimestampUs{5}, 0, tm::Source::crsf);
    expected.small_text(0, 10, coretx::ui::tr::telemetry_full);
    for (int y{10}; y < 16; ++y) {
        for (int x{0}; x < 128; ++x) {
            if (display.pixel_at(x, y) != expected.pixel_at(x, y)) {
                return false;
            }
        }
    }
    pool.clear(tm::Source::crsf);
    pool.publish(overflow, 1000, TimestampUs{6});
    return !pool.full() && (pool.entries().size() == 3) && (pool.find(local)->value == 260) &&
           (pool.find(remote)->value == 300) && (pool.find(overflow)->value == 1000);
}

constexpr bool independent_freshness() {
    for (const std::uint32_t base : {0U, 0xFFFFF000U}) {
        tm::Pool pool{};
        const tm::Key remote{tm::Source::crsf, tm::Quantity::link_quality};
        pool.publish(tm::transmitter_battery, 6200, TimestampUs{base});
        pool.publish(remote, 0, TimestampUs{base + 100});
        pool.service(TimestampUs{base + 500'000});
        if (pool.find(tm::transmitter_battery)->fresh(TimestampUs{base + 500'000}) ||
            !pool.find(remote)->fresh(TimestampUs{base + 500'000})) {
            return false;
        }
        pool.publish(tm::transmitter_battery, 6200, TimestampUs{base});
        pool.service(TimestampUs{base + 2'000'100});
        // Expired readings stay expired even after an entire 32-bit timer wrap.
        if (pool.find(tm::transmitter_battery)->fresh(TimestampUs{base}) ||
            pool.find(remote)->fresh(TimestampUs{base + 100})) {
            return false;
        }
        pool.publish(tm::transmitter_battery, 6100, TimestampUs{base + 2'000'101});
        pool.invalidate(tm::transmitter_battery);
        if (pool.find(tm::transmitter_battery)->fresh(TimestampUs{base + 2'000'101})) {
            return false;
        }
        pool.publish(tm::transmitter_battery, 6000, TimestampUs{base + 2'000'102});
        pool.clear(tm::Source::crsf);
        if (!pool.find(tm::transmitter_battery)->fresh(TimestampUs{base + 2'000'102}) ||
            pool.find(remote)) {
            return false;
        }
    }
    return true;
}

constexpr bool decoder_adapters() {
    tm::Pool pool{};
    coretx::crsf::Telemetry crsf{};
    fw::publish_telemetry(crsf, pool, TimestampUs{0});
    if (!pool.entries().empty()) {
        return false;
    }
    std::array<std::uint8_t, 14> frame{0xEA, 0x0C, 0x14, 0xB5, 0xAE, 97, 0xF8};
    frame.back() = coretx::crsf::crc8(std::span{frame}.subspan(2, 11));
    for (const auto byte : frame) {
        crsf.push(byte, TimestampUs{100});
    }
    fw::publish_telemetry(crsf, pool, TimestampUs{200});
    const tm::Key rssi{tm::Source::crsf, tm::Quantity::rssi, 1};
    const tm::Key lq{tm::Source::crsf, tm::Quantity::link_quality};
    if ((pool.entries().size() != 4) || (pool.find(rssi)->value != -75) ||
        (pool.find(lq)->value != 97) || (pool.find(lq)->updated_at != TimestampUs{100})) {
        return false;
    }
    crsf.invalidate();
    fw::publish_telemetry(crsf, pool, TimestampUs{201});
    if (pool.find(lq)->valid) {
        return false;
    }
    for (const auto byte : frame) {
        crsf.push(byte, TimestampUs{300});
    }
    fw::publish_telemetry(crsf, pool, TimestampUs{301});
    if (!pool.find(lq)->valid) {
        return false;
    }
    fw::publish_telemetry(crsf, pool, TimestampUs{1'000'000});
    pool.service(TimestampUs{2'000'300});
    if (pool.find(lq)->valid) {
        return false;
    }

    coretx::afhds2a::Session afhds{};
    if (!afhds.initialize({0x12345678}, {0xCAFEBABE})) {
        return false;
    }
    fw::publish_telemetry(afhds.telemetry(), pool);
    const tm::Key errors{tm::Source::afhds2a, tm::Quantity::receiver_error};
    if (pool.find(errors)) {
        return false;
    }
    coretx::afhds2a::Received packet{};
    packet.fill(0xFF);
    const auto header = coretx::afhds2a::header(0xAA, {0x12345678}, {0xCAFEBABE});
    std::copy_n(header.begin(), 9, packet.begin());
    packet[9] = 0xFE;
    packet[11] = 25;
    if (!afhds.receive(packet, TimestampUs{500})) {
        return false;
    }
    fw::publish_telemetry(afhds.telemetry(), pool);
    if ((pool.find(errors)->value != 25) || (pool.find(errors)->updated_at != TimestampUs{500})) {
        return false;
    }
    packet[0] = 0xAC;
    packet[11] = 0;
    if (!afhds.receive(packet, TimestampUs{1'000'000})) {
        return false;
    }
    fw::publish_telemetry(afhds.telemetry(), pool);
    pool.service(TimestampUs{2'000'500});
    if (pool.find(errors)->valid || (pool.find(errors)->value != 25)) {
        return false;
    }
    fw::publish_telemetry(afhds.telemetry(), pool);
    if (pool.find(errors)->valid) {
        return false;
    }
    afhds.start_bind(TimestampUs{2'000'501});
    return !afhds.telemetry().received;
}

constexpr bool afhds_sensor_instances() {
    coretx::afhds2a::Session session{};
    if (!session.initialize({0x12345678}, {0xCAFEBABE})) return false;
    coretx::afhds2a::Received packet{};
    packet.fill(0xFF);
    const auto header = coretx::afhds2a::header(0xAA, {0x12345678}, {0xCAFEBABE});
    std::copy_n(header.begin(), 9, packet.begin());
    const std::array<std::uint8_t, 16> sensors{
        0x01, 0, 0x9A, 0x01, // 1.0 C
        0x01, 1, 0x86, 0x01, // -1.0 C
        0x03, 1, 0xB0, 0x04, // 12.00 V
        0x05, 0, 0xFA, 0x00  // 2.50 A
    };
    std::copy(sensors.begin(), sensors.end(), packet.begin() + 9);
    if (!session.receive(packet, TimestampUs{100})) return false;
    tm::Pool pool{};
    fw::publish_telemetry(session, pool);
    const tm::Key first{tm::Source::afhds2a, tm::Quantity::temperature, 0, 0x01};
    const tm::Key second{tm::Source::afhds2a, tm::Quantity::temperature, 1, 0x01};
    const tm::Key voltage{tm::Source::afhds2a, tm::Quantity::flight_battery_voltage, 1, 0x03};
    const tm::Key amps{tm::Source::afhds2a, tm::Quantity::current, 0, 0x05};
    if (!pool.find(first) || pool.find(first)->value != 10 ||
        !pool.find(second) || pool.find(second)->value != -10 ||
        !pool.find(voltage) || pool.find(voltage)->value != 12000 ||
        !pool.find(amps) || pool.find(amps)->value != 2500 ||
        tm::sensor_id(first) == tm::sensor_id(second) ||
        !tm::is_afhds_sensor(tm::sensor_id(first))) return false;
    packet.fill(0xFF);
    packet[0] = 0xAC;
    std::copy_n(header.begin() + 1, 8, packet.begin() + 1);
    const std::array<std::uint8_t, 17> gps{
        0xFD, 2, 14, 3, 10,
        0xEB, 0x32, 0xA4, 0xF8, // -12.3456789 degrees
        0xD2, 0x38, 0xFB, 0x0D, // 23.4567890 degrees
        0xC7, 0xCF, 0xFF, 0xFF  // -123.45 m
    };
    std::copy(gps.begin(), gps.end(), packet.begin() + 9);
    if (!session.receive(packet, TimestampUs{200})) return false;
    fw::publish_telemetry(session, pool);
    const tm::Key latitude{tm::Source::afhds2a, tm::Quantity::rpm, 2, 0x80};
    const tm::Key longitude{tm::Source::afhds2a, tm::Quantity::rpm, 2, 0x81};
    const tm::Key altitude{tm::Source::afhds2a, tm::Quantity::rpm, 2, 0x82};
    const tm::Key sats{tm::Source::afhds2a, tm::Quantity::rpm, 2, 0x0B};
    if (!pool.find(latitude) || pool.find(latitude)->value != -123456789 ||
        !pool.find(longitude) || pool.find(longitude)->value != 234567890 ||
        !pool.find(altitude) || pool.find(altitude)->value != -12345 ||
        !pool.find(sats) || pool.find(sats)->value != 10) return false;
    coretx::telemetry::DashboardSettings settings{true, {tm::sensor_id(first),
                                                         tm::sensor_id(second),
                                                         tm::sensor_id(voltage)}};
    if (!coretx::storage::detail::valid_telemetry_dashboard(settings)) return false;
    settings.pins[0] |= 0x01000000U;
    if (coretx::storage::detail::valid_telemetry_dashboard(settings)) return false;
    pool.service(TimestampUs{2'000'100});
    fw::publish_telemetry(session, pool);
    return !pool.find(first)->valid;
}

constexpr bool afhds_sensor_pool_lifecycle() {
    coretx::afhds2a::Session session{};
    if (!session.initialize({0x12345678}, {0xCAFEBABE})) return false;
    coretx::afhds2a::Received packet{};
    packet.fill(0xFF);
    const auto header = coretx::afhds2a::header(0xAA, {0x12345678}, {0xCAFEBABE});
    std::copy_n(header.begin(), 9, packet.begin());
    packet[9] = 0x02;
    packet[11] = 42;
    packet[12] = 0;
    for (std::uint8_t instance{}; instance < 16; ++instance) {
        packet[10] = instance;
        if (!session.receive(packet, TimestampUs{instance}) || session.sensors_full()) return false;
    }
    if (session.sensors().size() != 16) return false;
    packet[10] = 16;
    if (!session.receive(packet, TimestampUs{20}) || !session.sensors_full() ||
        session.sensors().size() != 16) return false;
    packet[10] = 3;
    packet[11] = 77;
    if (!session.receive(packet, TimestampUs{21}) || session.sensors()[3].value != 77 ||
        session.sensors()[3].updated_at != TimestampUs{21}) return false;
    session.start_bind(TimestampUs{22});
    if (!session.sensors().empty() || session.sensors_full()) return false;
    session.cancel_bind();
    return session.receive(packet, TimestampUs{23}) && session.sensors().size() == 1 &&
           session.sensors()[0].instance == 3 && session.sensors()[0].value == 77 &&
           session.sensors()[0].updated_at == TimestampUs{23};
}

constexpr bool afhds_combined_sensors_and_display() {
    coretx::afhds2a::Session session{};
    if (!session.initialize({0x12345678}, {0xCAFEBABE})) return false;
    coretx::afhds2a::Received packet{};
    packet.fill(0xFF);
    const auto header = coretx::afhds2a::header(0xAC, {0x12345678}, {0xCAFEBABE});
    std::copy_n(header.begin(), 9, packet.begin());
    const std::array<std::uint8_t, 28> sensors{
        0xF0, 1, 10, 0xB0, 0x04, 0xA4, 0x01, 0xFA, 0x00, 0, 0, 0, 0,
        0xEF, 1, 12, 0x9C, 0xFF, 0, 0, 0, 0, 0xCE, 0xFF, 0, 0, 0, 0
    };
    std::copy(sensors.begin(), sensors.end(), packet.begin() + 9);
    if (!session.receive(packet, TimestampUs{100})) return false;
    tm::Pool pool{};
    fw::publish_telemetry(session, pool);
    const tm::Key voltage{tm::Source::afhds2a, tm::Quantity::flight_battery_voltage, 1, 0x03};
    const tm::Key acceleration{tm::Source::afhds2a, tm::Quantity::rpm, 1, 0x0C};
    const tm::Key roll{tm::Source::afhds2a, tm::Quantity::rpm, 1, 0x0F};
    if (!pool.find(voltage) || pool.find(voltage)->value != 12000 ||
        !pool.find(acceleration) || pool.find(acceleration)->value != -100 ||
        !pool.find(roll) || pool.find(roll)->value != -50) return false;

    tm::Pool display_pool{};
    const tm::Key temperature{tm::Source::afhds2a, tm::Quantity::temperature, 1, 0x01};
    display_pool.publish(temperature, -10, TimestampUs{100});
    fw::TelemetryDashboard page{};
    coretx::ui::Framebuffer display{}, expected{};
    page.render(display, {}, display_pool, TimestampUs{100});
    expected.compact();
    expected.text(24, 10, "Temp");
    expected.unsigned_number(58, 10, 1);
    expected.text(105, 10, "-1.0C");
    for (int y{10}; y < 16; ++y) {
        for (int x{24}; x < 125; ++x) {
            if (display.pixel_at(x, y) != expected.pixel_at(x, y)) return false;
        }
    }
    display_pool.service(TimestampUs{2'000'100});
    page.render(display, {}, display_pool, TimestampUs{2'000'100});
    expected.clear();
    expected.compact();
    expected.text(117, 10, "--");
    for (int y{10}; y < 16; ++y) {
        for (int x{100}; x < 125; ++x) {
            if (display.pixel_at(x, y) != expected.pixel_at(x, y)) return false;
        }
    }
    return true;
}

#if defined(CORETX_MULTI_CRSF) && CORETX_MULTI_CRSF
constexpr bool multi_crsf_sources() {
    using enum tm::Quantity;
    static_assert(tm::crsf_source(0) == tm::Source::crsf);
    static_assert(tm::crsf_source(1) == tm::Source::crsf2);
    static_assert(tm::crsf_source(2) == tm::Source::crsf3);
    static_assert(tm::crsf_source(255) != tm::Source::local);
    static_assert(tm::crsf_source(255) != tm::Source::afhds2a);

    tm::FixedPool<40> pool{};
    std::array<coretx::crsf::Telemetry, 4> decoders{};
    const tm::Key local{tm::Source::local, temperature};
    const tm::Key afhds{tm::Source::afhds2a, flight_battery_voltage};
    pool.publish(local, 10, TimestampUs{100});
    pool.publish(afhds, 20, TimestampUs{100});
    for (std::uint8_t i{}; i < decoders.size(); ++i) {
        std::array<std::uint8_t, 14> link{0xEA, 12, 0x14, 0xB5, 0xAE,
                                          static_cast<std::uint8_t>(90 + i), 0xF8};
        link.back() = coretx::crsf::crc8(std::span{link}.subspan(2, 11));
        std::array<std::uint8_t, 12> battery{0xEA, 10, 0x08, 0,
                                             static_cast<std::uint8_t>(52 + i)};
        battery.back() = coretx::crsf::crc8(std::span{battery}.subspan(2, 9));
        const TimestampUs sampled_at{100U + 100U * i};
        for (const auto byte : link) {
            decoders[i].push(byte, sampled_at);
        }
        for (const auto byte : battery) {
            decoders[i].push(byte, sampled_at);
        }
        fw::publish_telemetry(decoders[i], pool, sampled_at, coretx::RxVoltageSource::automatic,
                              0, tm::crsf_source(i));
    }
    const auto key = [](const std::uint8_t link, const tm::Quantity quantity,
                        const std::uint8_t instance = 0) constexpr {
        return tm::Key{tm::crsf_source(link), quantity, instance};
    };
    for (std::uint8_t i{}; i < decoders.size(); ++i) {
        const auto* quality = pool.find(key(i, link_quality));
        const auto* voltage = pool.find(key(i, flight_battery_voltage));
        const auto* signal = pool.find(key(i, rssi, 1));
        if (!quality || !voltage || !signal || quality->value != 90 + i ||
            voltage->value != (52 + i) * 100 || signal->value != -75) {
            return false;
        }
    }
    const auto last = key(255, link_quality);
    const auto last_battery = key(255, flight_battery_voltage);
    pool.publish(last, 77, TimestampUs{400});
    pool.publish(last_battery, 8000, TimestampUs{400});
    pool.invalidate(key(3, rssi, 1));
    if (pool.find(key(3, rssi, 1))->valid || !pool.find(key(3, rssi, 2))->valid ||
        !pool.find(key(2, rssi, 1))->valid) {
        return false;
    }
    decoders[1].invalidate();
    fw::publish_telemetry(decoders[1], pool, TimestampUs{500}, coretx::RxVoltageSource::automatic,
                          0, tm::crsf_source(1));
    if (pool.find(key(1, link_quality))->valid ||
        pool.find(key(1, flight_battery_voltage))->valid ||
        !pool.find(key(2, link_quality))->valid || !pool.find(key(0, link_quality))->valid) {
        return false;
    }
    pool.service(TimestampUs{2'000'100});
    if (pool.find(key(0, link_quality))->valid || !pool.find(key(2, link_quality))->valid ||
        !pool.find(key(0, flight_battery_voltage))->valid || pool.find(afhds)->valid ||
        !pool.find(last)->valid) {
        return false;
    }
    pool.service(TimestampUs{5'000'100});
    if (pool.find(key(0, flight_battery_voltage))->valid ||
        !pool.find(key(2, flight_battery_voltage))->valid || !pool.find(last_battery)->valid) {
        return false;
    }
    pool.clear(tm::crsf_source(2));
    if (pool.find(key(2, link_quality)) || pool.find(key(2, flight_battery_voltage)) ||
        !pool.find(key(3, flight_battery_voltage)) || !pool.find(last) ||
        !pool.find(local) || !pool.find(afhds)) {
        return false;
    }
    pool.service(TimestampUs{5'000'400});
    return !pool.find(last_battery)->valid;
}
static_assert(multi_crsf_sources());
#endif

constexpr bool crsf_battery_voltage() {
    for (const std::uint32_t base : {0U, 0xFFFFF000U}) {
        coretx::crsf::Telemetry decoder{};
        tm::Pool pool{};
        std::array<std::uint8_t, 12> frame{0xEA, 10, 0x08, 0, 52, 0, 123, 1, 2, 3, 100};
        const auto checksum = [&]() constexpr {
            frame.back() = coretx::crsf::crc8(std::span{frame}.subspan(2, 9));
        };
        const auto push = [&](const auto& bytes, const std::uint32_t offset) constexpr {
            for (const auto byte : bytes) {
                decoder.push(byte, TimestampUs{base + offset});
            }
            fw::publish_telemetry(decoder, pool, TimestampUs{base + offset});
        };
        checksum();
        auto corrupt = frame;
        corrupt.back() ^= 1;
        push(corrupt, 50);
        const tm::Key voltage{tm::Source::crsf, tm::Quantity::flight_battery_voltage};
        if (pool.find(voltage) || (decoder.crc_errors() == 0)) {
            return false;
        }
        decoder.reset_stream();
        push(frame, 100);
        const auto* entry = pool.find(voltage);
        if (!entry || (entry->value != 5200) ||
            (entry->updated_at != TimestampUs{base + 100}) ||
            !entry->fresh(TimestampUs{base + 100}) || decoder.fresh(TimestampUs{base + 100})) {
            return false;
        }
        if constexpr (fw::features::crsf_basic_battery_details) {
            using enum tm::Quantity;
            const auto* amps = pool.find({tm::Source::crsf, current});
            const auto* used = pool.find({tm::Source::crsf, consumption});
            const auto* remaining = pool.find({tm::Source::crsf, battery_remaining});
            if (!amps || amps->value != 12'300 || !used || used->value != 0x010203 ||
                !remaining || remaining->value != 100 || amps->updated_at != entry->updated_at) {
                return false;
            }
        }
        std::array<std::uint8_t, 11> short_frame{0xEA, 9, 0x08, 0, 60};
        short_frame.back() = coretx::crsf::crc8(std::span{short_frame}.subspan(2, 8));
        push(short_frame, 200);
        if ((decoder.framing_errors() == 0) ||
            (decoder.battery().updated_at != TimestampUs{base + 100})) {
            return false;
        }
        std::array<std::uint8_t, 14> link{0xEA, 12, 0x14, 0xB5, 0xAE, 97, 0xF8};
        link.back() = coretx::crsf::crc8(std::span{link}.subspan(2, 11));
        push(link, 1'000'000);
        const TimestampUs before_expiry{base + 5'000'099};
        decoder.service(before_expiry);
        fw::publish_telemetry(decoder, pool, before_expiry);
        pool.service(before_expiry);
        if (!entry->fresh(before_expiry) || entry->updated_at != TimestampUs{base + 100} ||
            decoder.fresh(before_expiry)) {
            return false;
        }
        push(link, 5'000'099);
        const TimestampUs expiry{base + 5'000'100};
        pool.service(expiry);
        decoder.service(expiry);
        fw::publish_telemetry(decoder, pool, expiry);
        if (entry->valid || decoder.battery().valid || !decoder.fresh(expiry)) {
            return false;
        }
        fw::publish_telemetry(decoder, pool, TimestampUs{base + 100});
        if (pool.find(voltage)->valid) {
            return false;
        }
        frame[4] = 0;
        checksum();
        push(frame, 8'000'000);
        if (!pool.find(voltage)->valid || (pool.find(voltage)->value != 0) ||
            decoder.fresh(TimestampUs{base + 8'000'000})) {
            return false;
        }
        decoder.invalidate();
        fw::publish_telemetry(decoder, pool, TimestampUs{base + 8'000'001});
        if (pool.find(voltage)->valid) {
            return false;
        }
        frame[3] = frame[4] = 0xFF;
        checksum();
        push(frame, 8'000'002);
        if (pool.find(voltage)->valid) {
            return false;
        }
        std::array<std::uint8_t, 13> sensor{0xEA, 11, 0x08, 0x01, 0x02, 0, 0, 0, 0, 0, 100, 4};
        sensor.back() = coretx::crsf::crc8(std::span{sensor}.subspan(2, 10));
        push(sensor, 8'000'003);
        const tm::Key numbered{tm::Source::crsf, tm::Quantity::flight_battery_voltage, 4};
        if (!pool.find(numbered) || (pool.find(numbered)->value != 25'800) ||
            !pool.find(numbered)->valid) {
            return false;
        }
        decoder.select_voltage(coretx::crsf::CRSF_FRAMETYPE_BATTERY_SENSOR, 4);
        sensor[4] = 0x03;
        sensor.back() = coretx::crsf::crc8(std::span{sensor}.subspan(2, 10));
        for (const auto byte : sensor) {
            decoder.push(byte, TimestampUs{base + 8'000'004});
        }
        frame[3] = 0;
        frame[4] = 52;
        checksum();
        push(frame, 8'000'004);
        if (decoder.battery().instance != 4 || pool.find(numbered)->value != 25'900 ||
            pool.find(voltage)->valid != fw::features::crsf_basic_battery_details) {
            return false;
        }
        if constexpr (fw::features::crsf_basic_battery_details) {
            const auto* auxiliary = pool.find({tm::Source::crsf, tm::Quantity::current, 4});
            if (!auxiliary || !auxiliary->valid || auxiliary->value != 0 ||
                auxiliary->fresh(TimestampUs{base + 13'000'004})) {
                return false;
            }
        }
    }

    return true;
}

constexpr bool dashboard_favorites() {
    struct Store {
        struct Data {
            coretx::Model model{};
        } data_;
        bool writable{true};
        constexpr Data& data() noexcept { return data_; }
        constexpr bool save() const noexcept { return writable; }
        constexpr const char* message() const noexcept { return nullptr; }
    } store;
    fw::TelemetryDashboard page{};
    tm::Pool pool{};
    using fw::Key;
    if (page.handle(Key::ok, pool.entries(), store)) {
        return false;
    }
    const tm::Key voltage{tm::Source::afhds2a, tm::Quantity::receiver_voltage, 1};
    const tm::Key error{tm::Source::afhds2a, tm::Quantity::receiver_error};
    pool.publish(voltage, 5000, TimestampUs{1});
    pool.publish(error, 0, TimestampUs{2});
    pool.publish(voltage, 4900, TimestampUs{3});
    const auto handle = [&](Key key) { return page.handle(key, pool.entries(), store); };
    const auto& pins = store.data().model.telemetry_dashboard.pins;
    if (!handle(Key::ok) || !handle(Key::ok) || pins[0] != tm::sensor_id(voltage) ||
        !handle(Key::down) || !handle(Key::ok) || pins[1] != tm::sensor_id(error) ||
        !handle(Key::ok_long) || !handle(Key::up) || pins[0] != tm::sensor_id(error) ||
        pins[1] != tm::sensor_id(voltage)) {
        return false;
    }
    pool.clear(tm::Source::afhds2a);
    store.writable = false;
    if (!handle(Key::cancel) || !handle(Key::ok) || pins[0] != tm::sensor_id(error)) {
        return false;
    }
    store.writable = true;
    if (!handle(Key::ok) || pins[0] != tm::sensor_id(voltage) || pins[1] != 0 ||
        !handle(Key::cancel) || page.browsing()) {
        return false;
    }
    store.data().model.telemetry_dashboard.pins = {};
    for (std::uint8_t i = 0; i < 7; ++i) {
        pool.publish({tm::Source::afhds2a, tm::Quantity::receiver_voltage, i}, 4900, TimestampUs{4});
    }
    if (!handle(Key::ok)) {
        return false;
    }
    for (std::uint8_t i = 0; i < 6; ++i) {
        if (!handle(Key::ok) ||
            pins[i] != tm::sensor_id({tm::Source::afhds2a, tm::Quantity::receiver_voltage, i}) ||
            !handle(Key::down)) {
            return false;
        }
    }
    const auto full = pins;
    return handle(Key::ok) && pins == full;
}
static_assert(dashboard_favorites());

constexpr bool native_crsf_sensor_groups() {
    namespace crsf = coretx::crsf;
    if constexpr (!fw::features::crsf_sensor_catalog) {
        return true;
    }
    crsf::SensorCatalog catalog{};
    crsf::Telemetry first{}, second{};
    first.observe_sensors(catalog, 0);
    second.observe_sensors(catalog, 1);
    const auto push = [](crsf::Telemetry& decoder, std::uint8_t type,
                         std::span<const std::uint8_t> payload, bool valid = true) {
        std::array<std::uint8_t, 64> bytes{0xEA, static_cast<std::uint8_t>(payload.size() + 2), type};
        std::copy(payload.begin(), payload.end(), bytes.begin() + 3);
        const auto frame = std::span{bytes}.first(payload.size() + 4);
        frame.back() = static_cast<std::uint8_t>(
            crsf::crc8(frame.subspan(2, payload.size() + 1)) ^ (valid ? 0 : 1));
        for (const auto byte : frame) {
            decoder.push(byte, TimestampUs{100});
        }
    };
    constexpr std::array<std::uint8_t, 3> volts{0x80, 0x13, 0xFA};
    constexpr std::array<std::uint8_t, 5> cells{1, 0x0F, 0xA0, 0x0D, 0xAC};
    constexpr std::array<std::uint8_t, 5> temperature{0xEC, 0x00, 0xFA, 0xFF, 0xCE};
    constexpr std::array<std::uint8_t, 4> rpm{0, 0xFF, 0xFC, 0x18};
    push(first, crsf::CRSF_FRAMETYPE_CELLS, volts, false);
    push(second, crsf::CRSF_FRAMETYPE_TEMP, std::span{temperature}.first(4));
    if (!catalog.groups().empty()) {
        return false;
    }
    push(first, crsf::CRSF_FRAMETYPE_CELLS, volts);
    push(second, crsf::CRSF_FRAMETYPE_CELLS, cells);
    push(first, crsf::CRSF_FRAMETYPE_RPM, rpm);
    push(second, crsf::CRSF_FRAMETYPE_TEMP, std::span{temperature}.first(3));
    push(first, crsf::CRSF_FRAMETYPE_CELLS, std::span{volts}.first(3));
    push(second, crsf::CRSF_FRAMETYPE_TEMP, temperature);
    constexpr std::array<std::uint8_t, 5> multiple_volts{0x80, 0x13, 0xFA, 0x0F, 0xA0};
    push(first, crsf::CRSF_FRAMETYPE_CELLS, multiple_volts);
    const auto groups = catalog.groups();
    if (groups.size() != 4 || groups[0].id != tm::crsf_group_id(0, crsf::CRSF_FRAMETYPE_CELLS, 0x80) ||
        groups[1].id != tm::crsf_group_id(1, crsf::CRSF_FRAMETYPE_CELLS, 1)) {
        return false;
    }
    const auto reading = [&](std::size_t group, std::size_t index) {
        return crsf::sensor_reading(groups[group].id, catalog.payload(groups[group]), index);
    };
    if (reading(0, 0).magnitude != 5114 || reading(0, 1).magnitude != 4000 ||
        reading(1, 0).magnitude != 7500 || reading(1, 1).magnitude != 3500 ||
        reading(1, 3).magnitude != 3500 || !reading(2, 0).negative ||
        reading(2, 0).magnitude != 1000 || reading(3, 0).magnitude != 250 ||
        !reading(3, 1).negative || reading(3, 1).magnitude != 50 ||
        first.cells().valid || second.cells().valid) {
        return false;
    }
    catalog.invalidate(1);
    return groups[0].fresh(TimestampUs{101}) && !groups[1].fresh(TimestampUs{101}) &&
           !groups[0].fresh(TimestampUs{5'000'100});
}
static_assert(native_crsf_sensor_groups());

constexpr bool native_crsf_fixed_frame_readings() {
    namespace crsf = coretx::crsf;
    constexpr std::array<std::uint8_t, 17> gps{
        0xFF, 0x67, 0x69, 0x80, 0, 0, 0, 0, 0, 125, 0, 25, 0x03, 0xE7, 9, 1, 2};
    constexpr std::array<std::uint8_t, 8> link_tx{81, 72, 99, 0xF6, 26, 5, 78, 1};
    crsf::SensorCatalog catalog{};
    catalog.observe(0, crsf::CRSF_FRAMETYPE_GPS, gps, TimestampUs{1});
    catalog.observe(0, crsf::CRSF_FRAMETYPE_LINK_STATISTICS_TX, std::span{link_tx}.first(6),
                    TimestampUs{1});
    const auto groups = catalog.groups();
    if (groups.size() != 2 || groups[0].size != 15 ||
        crsf::sensor_reading_count(groups[1].id, groups[1].size) != 6) {
        return false;
    }
    const auto latitude = crsf::sensor_reading(groups[0].id, catalog.payload(groups[0]), 0);
    const auto altitude = crsf::sensor_reading(groups[0].id, catalog.payload(groups[0]), 4);
    catalog.observe(0, crsf::CRSF_FRAMETYPE_LINK_STATISTICS_TX, link_tx, TimestampUs{2});
    const auto rate = crsf::sensor_reading(groups[1].id, catalog.payload(groups[1]), 5);
    const auto antenna = crsf::sensor_reading(groups[1].id, catalog.payload(groups[1]), 7);
    return latitude.negative && latitude.digits == 7 && latitude.magnitude == 10'000'000 &&
           altitude.negative && altitude.magnitude == 1 && rate.magnitude == 50 &&
           antenna.valid && antenna.magnitude == 1;
}
static_assert(native_crsf_fixed_frame_readings());

constexpr int selected_crsf_voltage() {
    if constexpr (!fw::features::crsf_cells) {
        return 0;
    }
    using coretx::RxVoltageSource;
    coretx::crsf::Telemetry decoder{};
    tm::Pool pool{};
    const auto push = [&](auto frame, const TimestampUs now) {
        frame.back() = coretx::crsf::crc8(std::span{frame}.subspan(2, frame.size() - 3));
        for (const auto byte : frame) {
            decoder.push(byte, now);
        }
    };
    constexpr TimestampUs sampled_at{100};
    decoder.select_voltage(coretx::crsf::CRSF_FRAMETYPE_CELLS, 7);
    push(std::to_array<std::uint8_t>({0xEA, 7, 0x0E, 7, 0x0F, 0xA0, 0x0D, 0xAC, 0}),
         sampled_at); // 4.00 V + 3.50 V.
    push(std::to_array<std::uint8_t>({0xEA, 5, 0x0E, 8, 0x0E, 0x10, 0}), sampled_at);
    push(std::to_array<std::uint8_t>({0xEA, 5, 0x0E, 0x80, 0x0F, 0xFF, 0}), sampled_at);
    push(std::to_array<std::uint8_t>({0xEA, 7, 0x0E, 7, 0xFF, 0xFF, 0x0D, 0xAC, 0}),
         TimestampUs{200});
    push(std::to_array<std::uint8_t>({0xEA, 4, 0x0E, 7, 0xFF, 0}), TimestampUs{300});
    if (decoder.framing_errors() != 1) {
        return __LINE__;
    }
    constexpr TimestampUs now{400};
    fw::publish_telemetry(decoder, pool, now, RxVoltageSource::cells_sum, 7);
    fw::publish_telemetry(decoder, pool, now, RxVoltageSource::cells_minimum, 7);
    const auto* sum = pool.find({tm::Source::crsf, tm::Quantity::cell_voltage_sum, 7});
    const auto* minimum = pool.find({tm::Source::crsf, tm::Quantity::cell_voltage_minimum, 7});
    if (!sum || !minimum || sum->value != 7500 || minimum->value != 3500 ||
        sum->updated_at != sampled_at || minimum->updated_at != sampled_at) {
        return __LINE__;
    }
    using Display = coretx::ui::Framebuffer;
    const auto render = [&](const RxVoltageSource source, const std::uint8_t instance,
                            const TimestampUs time) {
        Display display{};
        display.compact();
        fw::render_overview_header(display, pool, fw::RadioOutput::external, time, "Test", source,
                                   instance);
        return display;
    };
    const auto selected = render(RxVoltageSource::cells_minimum, 7, now);
    Display label{};
    label.compact();
    label.text(fw::OverviewLayout::rx_label_x, 0, "MIN");
    for (int x{fw::OverviewLayout::rx_label_x}; x < fw::OverviewLayout::rx_label_x + 12; ++x) {
        for (int y{}; y < 6; ++y) {
            if (selected.pixel_at(x, y) != label.pixel_at(x, y)) {
                return __LINE__;
            }
        }
    }
    const auto absent = render(RxVoltageSource::cells_minimum, 8, now);
    const auto stale = render(RxVoltageSource::cells_minimum, 7, TimestampUs{5'000'100});
    if (selected.bytes() == absent.bytes() || stale.bytes() != absent.bytes()) {
        return __LINE__;
    }
    pool.publish({tm::Source::crsf, tm::Quantity::flight_battery_voltage, 0}, 5000, now);
    pool.publish({tm::Source::crsf, tm::Quantity::flight_battery_voltage, 8}, 6000, now);
    return (render(RxVoltageSource::battery, 8, now).bytes() !=
                render(RxVoltageSource::automatic, 0, now).bytes() &&
            render(RxVoltageSource::battery, 7, now).bytes() !=
                render(RxVoltageSource::battery, 0, now).bytes()) ? 0 : __LINE__;
}

constexpr bool formatting_and_pages() {
    struct Case {
        tm::Quantity quantity{};
        std::int32_t value{};
        std::string_view text{};
    };
    for (const auto& test :
         {Case{tm::Quantity::transmitter_voltage, 6200, "6.20 V"},
          Case{tm::Quantity::current, -2345, "-2.34 A"},
          Case{tm::Quantity::temperature, -1, "-0.1 C"}, Case{tm::Quantity::rssi, -75, "-75 dBm"},
          Case{tm::Quantity::link_quality, 0, "0 %"},
          Case{tm::Quantity::consumption, std::numeric_limits<std::int32_t>::min(),
               "-2147483648 mAh"}}) {
        coretx::ui::Framebuffer display{};
        coretx::ui::Framebuffer expected{};
        const tm::Entry entry{test.value, TimestampUs{0}, {tm::Source::local, test.quantity}, true};
        fw::render_telemetry_value(entry, display, 18, TimestampUs{0});
        expected.text(128 - static_cast<int>(test.text.size()) * 6, 18, test.text);
        if (display.bytes() != expected.bytes()) {
            return false;
        }
        display.clear();
        expected.clear();
        fw::render_telemetry_value(entry, display, 18, TimestampUs{500'000});
        const std::string_view stale = coretx::ui::tr::stale;
        expected.text(128 - static_cast<int>(stale.size()) * 6, 18, stale);
        if (display.bytes() != expected.bytes()) {
            return false;
        }
    }
    tm::Pool pool{};
    for (std::uint8_t i{0}; i < 5; ++i) {
        pool.publish({tm::Source::local, tm::Quantity::temperature, i}, 250, TimestampUs{0});
    }
    coretx::ui::Framebuffer display{};
    fw::render_telemetry(pool, display, TimestampUs{0}, 1, tm::Source::local);
    coretx::ui::Framebuffer expected{};
    expected.text(10, 18, coretx::ui::tr::telemetry_temperature);
    expected.unsigned_number(
        10 +
            static_cast<int>(std::string_view{coretx::ui::tr::telemetry_temperature}.size() + 1) *
                6 -
            1,
        18, 4);
    for (int y{18}; y < 25; ++y) {
        for (int x{10}; x < 60; ++x) {
            if (display.pixel_at(x, y) != expected.pixel_at(x, y)) {
                return false;
            }
        }
    }
    return fw::telemetry_pages(pool) == 2;
}

constexpr bool unknown_quantity_is_explicit() {
    const tm::Entry entry{
        42, TimestampUs{0}, {tm::Source::local, static_cast<tm::Quantity>(255)}, true};
    coretx::ui::Framebuffer display{};
    coretx::ui::Framebuffer expected{};
    fw::render_telemetry_value(entry, display, 18, TimestampUs{0});
    const std::string_view unknown = coretx::ui::tr::unknown;
    expected.text(128 - static_cast<int>(unknown.size()) * 6, 18, unknown);
    return (display.bytes() == expected.bytes()) &&
           (tm::unit(entry.key.quantity) == tm::Unit::unknown);
}

constexpr bool receiver_voltage() {
    for (const auto mode :
         {coretx::afhds2a::ChannelMode::standard14, coretx::afhds2a::ChannelMode::extended16}) {
        coretx::afhds2a::Session session{};
        if (!session.initialize({0x12345678}, {0xCAFEBABE})) {
            return false;
        }
        session.set_channel_mode(mode);
        tm::Pool pool{};
        pool.publish(tm::transmitter_battery, 6200, TimestampUs{0});
        fw::publish_telemetry(session.telemetry(), pool);
        if (pool.entries().size() != 1) {
            return false;
        }
        const auto packet = [](const std::uint8_t type, const std::size_t offset,
                               const std::uint8_t id, const std::uint16_t value) {
            coretx::afhds2a::Received result{};
            result.fill(0xFF);
            const auto header = coretx::afhds2a::header(type, {0x12345678}, {0xCAFEBABE});
            std::copy_n(header.begin(), 9, result.begin());
            for (std::size_t i{9}; i < offset; i += 4) {
                result[i] = 0x01;
            }
            result[offset] = id;
            result[offset + 1] = 2;
            result[offset + 2] = static_cast<std::uint8_t>(value);
            result[offset + 3] = static_cast<std::uint8_t>(value >> 8);
            return result;
        };
        const tm::Key voltage{tm::Source::afhds2a, tm::Quantity::receiver_voltage, 2};
        const auto valid = packet(0xAA, 33, 0x00, 512);
        for (const std::size_t identity : {1U, 5U}) {
            auto unrelated = valid;
            unrelated[identity] ^= 1;
            if (session.receive(unrelated, TimestampUs{50}) || session.telemetry().voltage.received) {
                return false;
            }
        }
        if (!session.receive(valid, TimestampUs{100})) {
            return false;
        }
        fw::publish_telemetry(session.telemetry(), pool);
        const auto* entry = pool.find(voltage);
        if (!entry || (entry->value != 5120) ||
            (entry->updated_at != TimestampUs{100}) ||
            (pool.find(tm::transmitter_battery)->value != 6200)) {
            return false;
        }
        for (const std::uint8_t id : {std::uint8_t{0x03}, std::uint8_t{0x04}, std::uint8_t{0x7F},
                                      std::uint8_t{0xFC}, std::uint8_t{0xFD}}) {
            auto other = packet(0xAA, 9, id, 600);
            if ((id == 0xFC) || (id == 0xFD)) {
                other[13] = 0x00;
                other[15] = 1;
            }
            if (!session.receive(other, TimestampUs{200}) ||
                (session.telemetry().voltage.updated_at != TimestampUs{100}) ||
                (session.telemetry().voltage.centivolts != 512)) {
                return false;
            }
        }
        if (!session.receive(valid, TimestampUs{400})) {
            return false;
        }
        auto extended = packet(0xAC, 9, 0x00, 600);
        extended[11] = 4;
        if (!session.receive(extended, TimestampUs{500})) {
            return false;
        }
        auto terminated = valid;
        terminated[9] = 0xFF;
        if (!session.receive(terminated, TimestampUs{600})) {
            return false;
        }
        if (!session.receive(packet(0xAA, 9, 0xFE, 25), TimestampUs{1'000'000})) {
            return false;
        }
        fw::publish_telemetry(session.telemetry(), pool);
        pool.service(TimestampUs{2'000'400});
        const tm::Key errors{tm::Source::afhds2a, tm::Quantity::receiver_error};
        if (pool.find(voltage)->valid || !pool.find(errors)->valid ||
            (pool.find(voltage)->updated_at != TimestampUs{400})) {
            return false;
        }
        if (!session.receive(packet(0xAA, 9, 0x00, 0), TimestampUs{2'000'401})) {
            return false;
        }
        fw::publish_telemetry(session.telemetry(), pool);
        if (!pool.find(voltage)->valid || (pool.find(voltage)->value != 0)) {
            return false;
        }
        session.start_bind(TimestampUs{2'000'402});
        fw::publish_telemetry(session.telemetry(), pool);
        if (pool.find(voltage)->valid || session.telemetry().voltage.received ||
            (pool.find(tm::transmitter_battery)->value != 6200)) {
            return false;
        }
    }
    return true;
}

static_assert(receiver_voltage());
static_assert(crsf_battery_voltage());
static_assert(selected_crsf_voltage() == 0);
static_assert(sources_and_capacity());
static_assert(independent_freshness());
static_assert(decoder_adapters());
static_assert(afhds_sensor_instances());
static_assert(afhds_sensor_pool_lifecycle());
static_assert(afhds_combined_sensors_and_display());
static_assert(formatting_and_pages());
static_assert(unknown_quantity_is_explicit());
} // namespace

int main() {
#if defined(CORETX_MULTI_CRSF) && CORETX_MULTI_CRSF
    if (!multi_crsf_sources()) {
        std::fputs("Multi-CRSF telemetry tests failed\n", stderr);
        return 1;
    }
#endif
    if (!sources_and_capacity() || !independent_freshness() || !decoder_adapters() ||
        !afhds_sensor_instances() || !afhds_sensor_pool_lifecycle() ||
        !afhds_combined_sensors_and_display() ||
        !formatting_and_pages() || !unknown_quantity_is_explicit() || !receiver_voltage() ||
        !crsf_battery_voltage() || selected_crsf_voltage() != 0) {
        std::fputs("Unified telemetry tests failed\n", stderr);
        return 1;
    }
}
