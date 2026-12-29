// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/menu.hpp"
#include "boards/common/usb_protocol.hpp"
#include "static_fixture.hpp"

#include <cstdio>
#include <cstdlib>
#include <utility>

namespace {
namespace fw = coretx::firmware;
namespace md = fw::models;
using coretx::afhds2a::ChannelMode;
using coretx::firmware::Key;
using coretx::firmware::RadioOutput;
constexpr coretx::afhds2a::TxId tx{0x12345678};

struct Context {
    std::array<std::uint8_t, 16384> bytes{};
    fw::I2cError error{};
    bool fail_read{};
    bool corrupt_verify{};
    unsigned writes{};
    unsigned reads{};
    constexpr Context() { bytes.fill(0xFF); }
};
template <typename Test> struct Memory {
    static void reset() noexcept {}
    inline static constexpr std::size_t page_size = 64;
    static void select(std::uint8_t address) {
        if (address != 0x50) {
            std::abort();
        }
    }
    static void service(coretx::TimestampUs) {}
    static bool busy() { return false; }
    static fw::I2cError error() {
        auto& c = Test::context;
        return c.error;
    }
    static bool read(std::uint16_t address, std::span<std::uint8_t> bytes) {
        auto& c = Test::context;
        ++c.reads;
        if (c.fail_read) {
            c.error = fw::I2cError::timeout;
            return false;
        }
        if (((address + bytes.size()) > c.bytes.size()) || (bytes.size() > page_size)) {
            std::abort();
        }
        std::copy_n(c.bytes.begin() + address, bytes.size(), bytes.begin());
        if (c.corrupt_verify && (c.writes > 0)) {
            bytes[0] ^= 1;
        }
        return true;
    }
    static bool write(std::uint16_t address, std::span<const std::uint8_t> bytes) {
        auto& c = Test::context;
        if (((address + bytes.size()) > c.bytes.size()) || (bytes.size() > page_size) ||
            (((address % page_size) + bytes.size()) > page_size)) {
            std::abort();
        }
        std::copy(bytes.begin(), bytes.end(), c.bytes.begin() + address);
        ++c.writes;
        return true;
    }
};
constexpr fw::StorageProbeResult probe{fw::StorageProbeState::found, {}, 1};
constexpr coretx::firmware::RadioSettings legacy_radio{
    tx, {0x87654321}, RadioOutput::internal, ChannelMode::standard14};
template <typename Store>
void tick(Store& store, const coretx::Model& legacy = fw::diagnostic_model) {
    store.service(coretx::TimestampUs{1000}, probe, legacy, legacy_radio);
}
template <typename Store>
bool settle(Store& store, const coretx::Model& legacy = fw::diagnostic_model) {
    for (int i{0}; i < 1500; ++i) {
        tick(store, legacy);
        if (store.loaded() && !store.busy()) {
            return store.editable();
        }
    }
    return false;
}
template <typename Store>
bool boot(Store& store, const coretx::Model& legacy = fw::diagnostic_model) {
    store.initialize(tx);
    return settle(store, legacy);
}

bool legacy_curve_record(const md::Data& data, const std::uint8_t version, md::Record& record,
                         const std::size_t index = 7, const bool present = true) {
    namespace codec = coretx::storage::detail;
    if (version >= md::pre_switch_labels_format) {
        constexpr std::uint8_t old_version = fw::features::i6_switch_labels ? 24 : 23;
        if (!md::encode_native<false, false, old_version>(
                data, index, present, 0xFFFFFFFF, record)) return false;
        record[4] = version; // This fixture has neither labels nor an output-mode bit.
        codec::Writer crc{std::span{record}.last(4)};
        crc.word(coretx::storage::crc32(std::span{record}.first(md::record_size - 4)));
        return crc.good;
    }
    if (!md::encode(data, index, present, 0xFFFFFFFF, record)) {
        return false;
    }
    record[4] = version;
    std::fill(record.begin() + 34, record.end(), 0xFF);
    codec::Writer out{std::span{record}.first(md::record_size - 4), 34};
    const bool telemetry = version == md::telemetry_format_version;
    if (!codec::transfer_model_counts(out, data.model) ||
        !codec::transfer_model_lines(out, data.model, version >= 8, version >= 11, version) ||
        !codec::transfer_model_extension(out, data.model, version, telemetry) ||
        !codec::transfer_multiswitch(out, data.model, version >= 8, version >= 12) ||
        !codec::transfer_dashboard_options(out, data.model, true, telemetry, telemetry) ||
        !codec::transfer_multiswitch_controls(out, data.model)) {
        return false;
    }
    if ((version >= 8) && !md::transfer_curves(out, data.model, true)) {
        return false;
    }
    if ((version >= 9) && !codec::transfer_tank(out, data.model, true, version >= 10)) {
        return false;
    }
    if (telemetry &&
        !codec::transfer_telemetry_dashboard(out, data.model.telemetry_dashboard, true, false, true)) {
        return false;
    }
    codec::Writer crc{std::span{record}.last(4)};
    crc.word(coretx::storage::crc32(std::span{record}.first(md::record_size - 4)));
    return out.good;
}

bool codec() {
    md::Data data{};
    data.radio = legacy_radio;
    data.model.inputs.resize<coretx::max_input_lines>();
    data.model.mixes.resize<coretx::max_mix_lines>();
    for (std::size_t i{0}; i < data.model.inputs.size(); ++i) {
        data.model.inputs[i] = {};
        data.model.inputs[i].destination = static_cast<std::uint8_t>(i / 2);
        data.model.inputs[i].source.index = static_cast<std::uint8_t>(i);
        data.model.inputs[i].source.inverted = (i % 2) != 0;
        data.model.inputs[i].condition = {
            true, static_cast<std::uint8_t>(i),
            static_cast<coretx::SwitchPosition>(static_cast<int>(i % 9) - 1), (i % 2) != 0};
        data.model.inputs[i].side = static_cast<coretx::InputSide>(i % 3);
        data.model.inputs[i].trim = static_cast<coretx::TrimSource>(i % 6);
        data.model.inputs[i].curve = static_cast<std::uint8_t>(i % 5);
    }
    for (std::size_t i{0}; i < data.model.mixes.size(); ++i) {
        data.model.mixes[i] = {};
        data.model.mixes[i].destination = static_cast<std::uint8_t>(i / 2);
        data.model.mixes[i].source = {coretx::SourceKind::input, static_cast<std::uint8_t>(i % 8),
                                      (i % 2) != 0};
        data.model.mixes[i].condition = {
            true, static_cast<std::uint8_t>(i % 16),
            static_cast<coretx::SwitchPosition>(static_cast<int>(i % 9) - 1), (i % 2) != 0};
        data.model.mixes[i].carry_trim = (i % 2) == 0;
        data.model.mixes[i].curve = static_cast<std::uint8_t>(i % 5);
    }
    data.model.outputs[15].reversed = true;
    data.model.dashboard_channels = {16, 0, 9, 2, 0, 15, 1, 8};
    for (auto& line : data.model.logical_switches) {
        line.function = coretx::LogicalFunction::srff;
        line.a = 0;
        line.b = 1;
        line.position_a = line.position_b = coretx::SwitchPosition::down;
        line.inverted_b = line.inverted = true;
        line.threshold = -1024;
    }
    data.baud_index = 7;
    data.model.crsf_dashboard = true;
    data.model.multiswitch_beep = false;
    data.model.curves[3] = {{-99, -17, 99}, {100, -100, 73, 0, -19}};
    for (std::size_t i{0}; i < data.model.multiswitch.size(); ++i) {
        auto& page = data.model.multiswitch[i];
        page.address = static_cast<std::int16_t>(i == 3 ? 255 : i);
        page.layout = static_cast<coretx::MultiSwitchLayout>(i % 3);
        page.momentary = static_cast<std::uint8_t>(1U << i);
        for (std::size_t label{0}; label < page.labels.size(); ++label) {
            for (std::size_t character{0}; character < page.labels[label].size(); ++character) {
                const auto code = (i * 48 + label * 6 + character) % 96;
                page.labels[label][character] = code == 0 ? '\0' : static_cast<char>(31 + code);
            }
        }
    }
    auto& control = data.model.multiswitch[3].controls[7];
    control.set_address(127);
    control.set_output(0);
    control.set_condition({true, coretx::switch_count + 7, coretx::SwitchPosition::up, true});
    md::Record record{}, again{};
    if (!md::encode(data, 7, true, 0xFFFFFFFF, record)) {
        return false;
    }
    md::Data restored{};
    md::Info info{};
    if ((md::decode(record, 7, tx, restored, info) != 1) || !info.present ||
        (info.generation != 0xFFFFFFFF) || !md::encode(restored, 7, true, info.generation, again) ||
        (again != record) || (restored.model.dashboard_channels != data.model.dashboard_channels) ||
        (restored.model.logical_switches[7].function != coretx::LogicalFunction::srff) ||
        !restored.model.logical_switches[7].inverted_b ||
        (restored.model.logical_switches[7].threshold != -1024)) {
        return false;
    }
    if ((restored.model.multiswitch != data.model.multiswitch) || !restored.model.crsf_dashboard ||
        restored.model.multiswitch_beep || (restored.model.curves[3].x != data.model.curves[3].x) ||
        (restored.model.curves[3].y != data.model.curves[3].y)) {
        return false;
    }
    for (auto& page : data.model.multiswitch) {
        page.layout = coretx::MultiSwitchLayout::rows2_columns4;
    }
    for (std::size_t i{0}; i < data.model.inputs.size(); ++i) {
        if (restored.model.inputs[i].curve != data.model.inputs[i].curve) {
            return false;
        }
    }
    for (std::size_t i{0}; i < data.model.mixes.size(); ++i) {
        if (restored.model.mixes[i].curve != data.model.mixes[i].curve) {
            return false;
        }
    }
    for (const auto revision : {1U, 0x00AAAAAAU, 0x01555555U, md::review_required}) {
        data.hardware_revision = revision;
        if (!md::encode(data, 7, false, 0xFFFFFFFFU, record) ||
            md::decode(record, 7, tx, restored, info) != 1 || info.present ||
            restored.hardware_revision != revision || restored.baud_index != data.baud_index ||
            restored.radio != data.radio ||
            !md::encode(restored, 7, false, info.generation, again) || again != record) {
            return false;
        }
    }
    data.hardware_revision = 0;
    if (!legacy_curve_record(data, 6, record)) {
        return false;
    }
    if (md::decode<true>(record, 7, tx, restored, info) != 2) {
        return false;
    }
    data.model.multiswitch_beep = true;
    if (!legacy_curve_record(data, 6, record)) {
        return false;
    }
    restored.model.multiswitch_beep = false;
    if ((md::decode<true>(record, 7, tx, restored, info) != 1) ||
        !restored.model.multiswitch_beep ||
        !md::encode(restored, 7, true, info.generation, record) ||
        (restored.model.multiswitch != data.model.multiswitch)) {
        return false;
    }
    if ((restored.model.curves[3].x != coretx::Curve{}.x) ||
        (restored.model.curves[3].y != coretx::Curve{}.y)) {
        return false;
    }
    data.model.multiswitch_beep = false;
    if (!legacy_curve_record(data, 7, record)) {
        return false;
    }
    restored.model.curves[3] = data.model.curves[3];
    restored.model.inputs[0].curve = restored.model.mixes[0].curve = 4;
    if ((md::decode<true>(record, 7, tx, restored, info) != 1) || restored.model.multiswitch_beep ||
        (restored.model.curves[3].x != coretx::Curve{}.x) ||
        (restored.model.curves[3].y != coretx::Curve{}.y)) {
        return false;
    }
    for (const auto& line : restored.model.inputs) {
        if (line.curve != 0) {
            return false;
        }
    }
    for (const auto& line : restored.model.mixes) {
        if (line.curve != 0) {
            return false;
        }
    }
    if (!legacy_curve_record(data, 8, record) ||
        (md::decode<true>(record, 7, tx, restored, info) != 1) ||
        (restored.model.curves[3].x != data.model.curves[3].x) ||
        (restored.model.curves[3].y != data.model.curves[3].y) || restored.model.tank.enabled) {
        return false;
    }
    for (const auto& line : restored.model.mixes) {
        if (line.role != coretx::MixRole::manual) {
            return false;
        }
    }
    record = again;
    if ((md::decode(record, 6, tx, restored, info) != 2) ||
        (md::decode(record, 7, {0x87654321}, restored, info) != 2)) {
        return false;
    }
    record[60] ^= 1;
    if (md::decode(record, 7, tx, restored, info) != 2) {
        return false;
    }
    record = again;
    record[700] ^= 1;
    if (md::decode(record, 7, tx, restored, info) != 2) {
        return false;
    }
    record = again;
    record[4] = md::format_version + 1;
    coretx::storage::detail::Writer checksum{std::span{record}.last(4)};
    checksum.word(coretx::storage::crc32(std::span{record}.first(md::record_size - 4)));
    if (md::decode(record, 7, tx, restored, info) != 3) {
        return false;
    }
    for (auto& line : data.model.inputs) {
        line.curve = 4;
    }
    for (auto& line : data.model.mixes) {
        line.curve = 4;
    }
    if (!md::encode(data, 7, true, 1, record) || (md::decode(record, 7, tx, restored, info) != 1)) {
        return false;
    }
    for (const auto& line : restored.model.inputs) {
        if (line.curve != 4) {
            return false;
        }
    }
    for (const auto& line : restored.model.mixes) {
        if (line.curve != 4) {
            return false;
        }
    }
    data.model.multiswitch[0].labels[0][0] = '\x7f';
    return !md::encode(data, 7, true, 1, record);
}

bool tank_codec() {
    md::Data data{};
    data.radio = legacy_radio;
    data.model.inputs.resize<coretx::max_input_lines>();
    data.model.mixes.resize<17>();
    for (std::size_t i{0}; i < data.model.inputs.size(); ++i) {
        data.model.inputs[i].destination = static_cast<std::uint8_t>(i / 2);
        data.model.inputs[i].source.index = static_cast<std::uint8_t>(i);
        data.model.inputs[i].curve = 4;
    }
    for (std::size_t i{0}; i < data.model.mixes.size(); ++i) {
        data.model.mixes[i].destination = static_cast<std::uint8_t>(i / 2);
        data.model.mixes[i].source.index = static_cast<std::uint8_t>(i % coretx::input_count);
        data.model.mixes[i].curve = 4;
    }
    auto tank = data.model.tank;
    tank.enabled = true;
    tank.drive_input = 7;
    tank.steering_input = 6;
    tank.left_channel = 14;
    tank.right_channel = 15;
    tank.steering_percent = 73;
    tank.hysteresis_percent = 20;
    tank.reverse_steering = false;
    tank.third_motor = true;
    tank.third_channel = 13;
    if (!coretx::configure_tank(data.model, tank)) {
        return false;
    }
    tank = data.model.tank;
    data.model.curves[tank.third_curve - 1].y.back() = 73;
    md::Record record{}, again{};
    md::Data restored{};
    md::Info info{};
    if (!md::encode(data, 7, true, 11, record) ||
        (md::decode(record, 7, tx, restored, info) != 1) || (restored.model.tank != tank) ||
        !md::encode(restored, 7, true, info.generation, again) || (record != again) ||
        (restored.model.mixes.size() != coretx::max_mix_lines) ||
        (restored.model.curves != data.model.curves)) {
        return false;
    }
    for (std::size_t i{0}; i < restored.model.mixes.size(); ++i) {
        if ((restored.model.mixes[i].role != data.model.mixes[i].role) ||
            (restored.model.mixes[i].curve != data.model.mixes[i].curve)) {
            return false;
        }
    }
    data.model.tank.enabled = false;
    return !md::encode(data, 7, true, 11, record);
}

bool obsolete_models_can_be_recreated() {
    md::Data data{};
    data.radio = legacy_radio;
    md::Record current{};
    if (!md::encode(data, 0, true, 7, current)) {
        return false;
    }
    for (std::uint8_t version{1}; version < coretx::storage::oldest_format_version; ++version) {
        auto obsolete = current;
        obsolete[4] = version;
        coretx::storage::detail::Writer checksum{std::span{obsolete}.last(4)};
        checksum.word(coretx::storage::crc32(std::span{obsolete}.first(md::record_size - 4)));
        md::Info info{};
        if (md::decode(obsolete, 0, tx, data, info) != 3) {
            return false;
        }
    }
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    Test::reset();
    current[4] = 4;
    coretx::storage::detail::Writer checksum{std::span{current}.last(4)};
    checksum.word(coretx::storage::crc32(std::span{current}.first(md::record_size - 4)));
    std::copy(current.begin(), current.end(), Test::context.bytes.begin() + md::base);
    fw::ModelStorage<Test::Board> store{};
    store.initialize(tx);
    (void)settle(store);
    return !store.editable() && store.can_initialize() && store.initialize_models() &&
           settle(store) && store.editable() && (store.data().radio.output == RadioOutput::off);
}

bool model_transfer() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    Test::reset();
    Store store{};
    if (!boot(store)) {
        return false;
    }
    md::Record original{};
    if (!store.export_active(original)) {
        return false;
    }
    auto incoming = store.data();
    incoming.radio.transmitter = {0x11223344};
    incoming.radio.receiver = {0x99887766};
    incoming.radio.output = RadioOutput::external;
    incoming.name = {'U', 'S', 'B'};
    incoming.model.inputs[0].weight_percent = coretx::InputWeight::constant<61>();
    md::Record record{};
    if (!md::encode(incoming, 7, true, 10, record)) {
        return false;
    }
    const auto before = Test::context.bytes;
    auto invalid = record;
    invalid[100] ^= 1;
    if (store.import_active(invalid) || (Test::context.bytes != before)) {
        return false;
    }
    invalid = record;
    invalid[4] = md::format_version - 1;
    coretx::storage::detail::Writer crc{std::span{invalid}.last(4)};
    crc.word(coretx::storage::crc32(std::span{invalid}.first(md::record_size - 4)));
    if (store.import_active(invalid) || (Test::context.bytes != before)) {
        return false;
    }
    if (!md::encode(incoming, 7, false, 10, invalid) || store.import_active(invalid) ||
        (Test::context.bytes != before)) {
        return false;
    }
    const auto local_radio = store.data().radio;
    const auto local_baud = store.data().baud_index;
    if (!store.import_active(record) || store.export_active(invalid) || store.import_active(record)) {
        return false;
    }
    if (!settle(store) || !store.take_changed() || (store.data().name != incoming.name) ||
        (store.data().model.inputs[0].weight_percent != incoming.model.inputs[0].weight_percent) ||
        (store.data().radio.transmitter != local_radio.transmitter) ||
        (store.data().radio.receiver != local_radio.receiver) ||
        (store.data().radio.output != RadioOutput::off) ||
        (store.data().baud_index != local_baud)) {
        return false;
    }
    Store reboot{};
    if (!boot(reboot) || (reboot.data().name != incoming.name) ||
        (reboot.data().model.inputs[0].weight_percent != incoming.model.inputs[0].weight_percent) ||
        (reboot.data().radio.output != RadioOutput::off)) {
        return false;
    }
    return std::equal(before.begin(), before.begin() + md::base, Test::context.bytes.begin()) &&
           std::equal(before.begin() + fw::model_migration::address, before.end(),
                      Test::context.bytes.begin() + fw::model_migration::address);
}

bool usb_protocol_parser() {
    namespace usb = fw::usb;
    usb::Parser parser{};
    const auto send = [&](const usb::Command command, const std::span<const std::uint8_t> payload,
                          const bool corrupt = false) {
        std::array<std::uint8_t, usb::frame_size> frame{};
        const auto size = usb::encode(static_cast<std::uint8_t>(command), payload, frame);
        if (corrupt) {
            frame[size - 1] ^= 1;
        }
        usb::Request result{};
        for (std::size_t i{0}; i < size; ++i) {
            result = parser.receive(frame[i]);
        }
        return result;
    };
    std::array<std::uint8_t, 1> slot{7};
    if ((send(usb::Command::hello, {}).command != usb::Command::hello) ||
        (send(usb::Command::get, slot).slot != 7)) {
        return false;
    }
    slot[0] = 8;
    if (send(usb::Command::get, slot).command != usb::Command::invalid) {
        return false;
    }
    std::array<std::uint8_t, 7> begin{3};
    usb::put_word(begin.data() + 1, 768);
    usb::put_dword(begin.data() + 3, 0xABCD1234U);
    const auto put = send(usb::Command::put, begin);
    if ((put.command != usb::Command::put) || (put.slot != 3) ||
        (put.checksum != 0xABCD1234U)) {
        return false;
    }
    std::array<std::uint8_t, 4> payload{0xFE, 0x02, 0, 0xFF};
    const auto data = send(usb::Command::data, payload);
    if ((data.command != usb::Command::data) || (data.offset != 766) || (data.size != 2) ||
        (data.data[0] != 0) || (data.data[1] != 255)) {
        return false;
    }
    payload[0] = 0xFF;
    if ((send(usb::Command::data, payload).command != usb::Command::invalid) ||
        (send(usb::Command::data, std::span{payload}.first(2)).command != usb::Command::invalid) ||
        (send(usb::Command::hello, {}, true).command != usb::Command::invalid)) {
        return false;
    }
    return (send(usb::Command::commit, {}).command == usb::Command::commit) &&
           (send(usb::Command::abort, {}).command == usb::Command::abort);
}

bool usb_upload() {
    namespace usb = fw::usb;
    md::Data source{};
    source.radio = legacy_radio;
    md::Record record{};
    if (!md::encode(source, 0, true, 0, record)) {
        return false;
    }
    usb::Request start{usb::Command::put};
    start.slot = 3;
    start.checksum = coretx::storage::crc32(record);
    usb::Upload upload{};
    md::Record buffer{};
    if (!upload.begin(start, buffer) || upload.begin(start, buffer) || upload.finish() ||
        upload.record()) {
        return false;
    }
    for (std::size_t offset{0}; offset < record.size(); offset += 32) {
        usb::Request data{usb::Command::data};
        data.offset = static_cast<std::uint16_t>(offset);
        data.size = 32;
        std::copy_n(record.begin() + static_cast<std::ptrdiff_t>(offset), 32, data.data.begin());
        if (!upload.append(data) || upload.append(data)) {
            return false;
        }
    }
    if (!upload.finish() || !upload.record() || (*upload.record() != record) ||
        (upload.slot() != 3) || upload.finish()) {
        return false;
    }
    upload.abort();
    if (upload.record()) {
        return false;
    }
    ++start.checksum;
    if (!upload.begin(start, buffer)) {
        return false;
    }
    for (std::size_t offset{0}; offset < record.size(); offset += 32) {
        usb::Request data{usb::Command::data};
        data.offset = static_cast<std::uint16_t>(offset);
        data.size = 32;
        std::copy_n(record.begin() + static_cast<std::ptrdiff_t>(offset), 32, data.data.begin());
        if (!upload.append(data)) {
            return false;
        }
    }
    return !upload.finish() && !upload.record();
}

bool readable_old_formats_require_conversion() {
    constexpr std::uint8_t last_legacy_version = fw::features::i6_switch_labels ? 24 : 23;
    for (std::uint8_t version{coretx::storage::oldest_format_version};
         version <= last_legacy_version; ++version) {
        for (const unsigned variant : {0U, 1U, 2U, 3U}) {
            struct Scenario {};
            using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
            using Store = fw::ModelStorage<Test::Board>;
            Test::reset();
            auto& c = Test::context;
            Store initial{};
            if (!boot(initial)) {
                return false;
            }
            c.writes = 0;
            md::Data data{};
            data.radio = legacy_radio;
            md::Record record{};
            if (!md::encode(data, 0, true, 1, record)) {
                return false;
            }
            std::copy(record.begin(), record.end(), c.bytes.begin() + md::base);
            // Active model, inactive model, older backup bank and deleted-model record.
            const std::size_t slot = (variant == 1) || (variant == 3) ? 7 : 0;
            const std::size_t bank = variant == 2 ? 1 : 0;
            if (!legacy_curve_record(data, version, record, slot, variant != 3)) {
                return false;
            }
            md::Data decoded{};
            md::Info info{};
            if (md::decode<true>(record, slot, tx, decoded, info) != 1) {
                return false;
            }
            std::copy(record.begin(), record.end(),
                      c.bytes.begin() + md::base + (slot * 2 + bank) * md::record_size);
            const auto before = c.bytes;
            Store store{};
            store.initialize(tx);
            (void)settle(store);
            const bool exposed = !fw::features::full_model_scan_on_startup && slot != 0;
            if (!store.loaded() || store.editable() || store.busy() ||
                (store.can_convert() != fw::features::storage_converter) ||
                !store.recovery_required() || store.save() || (store.take_changed() != exposed) ||
                (store.message() != coretx::ui::tr::models_version) ||
                (store.detected_version() != version) ||
                (store.expected_version() != md::format_version) || (c.bytes != before) ||
                (c.writes != 0)) {
                return false;
            }
            if constexpr (!fw::features::storage_converter) {
                if (store.convert_models()) {
                    return false;
                }
                continue;
            }
            if (!store.convert_models() || !settle(store) || !store.editable() ||
                store.recovery_required() || store.can_convert() ||
                (store.data().radio != data.radio) || (store.data().name != data.name) ||
                !std::equal(c.bytes.begin(), c.bytes.begin() + md::base, before.begin()) ||
                !std::equal(c.bytes.begin() + md::directory_base,
                            c.bytes.begin() + fw::model_migration::address,
                            before.begin() + md::directory_base)) {
                return false;
            }
            const auto converted = c.bytes;
            Store reboot{};
            if (!boot(reboot) || reboot.recovery_required() || reboot.can_convert() ||
                (c.bytes != converted)) {
                return false;
            }
        }
    }
    return true;
}

bool conversion_preflight_refuses_unreadable_models() {
    if constexpr (!fw::features::storage_converter) {
        return true;
    }
    for (const bool future : {false, true}) {
        struct Scenario {};
        using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
        using Store = fw::ModelStorage<Test::Board>;
        Test::reset();
        auto& c = Test::context;
        Store initial{};
        if (!boot(initial)) {
            return false;
        }
        md::Data data{};
        data.radio = legacy_radio;
        md::Record record{};
        if (!legacy_curve_record(data, 9, record, 0)) {
            return false;
        }
        std::copy(record.begin(), record.end(), c.bytes.begin() + md::base);
        if (!md::encode(data, 7, true, 1, record)) {
            return false;
        }
        if (future) {
            record[4] = md::format_version + 1;
            coretx::storage::detail::Writer crc{std::span{record}.last(4)};
            crc.word(coretx::storage::crc32(std::span{record}.first(record.size() - 4)));
        } else {
            record[700] ^= 1;
        }
        std::copy(record.begin(), record.end(), c.bytes.begin() + md::base + 14 * md::record_size);
        const auto before = c.bytes;
        const auto writes = c.writes;
        Store store{};
        store.initialize(tx);
        (void)settle(store);
        if (!store.recovery_required() || store.can_convert() || store.convert_models() ||
            store.editable() || (c.bytes != before) || (c.writes != writes)) {
            return false;
        }
    }
    return true;
}

bool active_first_loading() {
    for (const std::size_t active : {0U, 3U, 7U}) {
        struct Scenario {};
        using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
        using Store = fw::ModelStorage<Test::Board>;
        Test::reset();
        auto& c = Test::context;
        md::Data data{};
        data.radio = legacy_radio;
        md::Record record{};
        for (std::size_t index{0}; index < md::count; ++index) {
            md::default_name(data.name, index);
            data.model.inputs[0].weight_percent = coretx::InputWeight::constant<61>();
            if (!md::encode(data, index, true, 0xFFFFFFFFU, record)) {
                return false;
            }
            std::copy(record.begin(), record.end(),
                      c.bytes.begin() + md::base + index * 2 * md::record_size);
            if (index == active) {
                data.model.inputs[0].weight_percent = coretx::InputWeight::constant<73>();
                if (!md::encode(data, index, true, 0, record)) {
                    return false;
                }
                std::copy(record.begin(), record.end(),
                          c.bytes.begin() + md::base + (index * 2 + 1) * md::record_size);
            }
        }
        std::array<std::uint8_t, 64> directory{};
        directory.fill(0xFF);
        coretx::storage::detail::Writer out{directory};
        out.word(md::directory_magic);
        out.field(std::uint8_t{1});
        out.field(static_cast<std::uint8_t>(active));
        out.word(std::uint32_t{0});
        coretx::storage::detail::Writer crc{std::span{directory}.last(4)};
        crc.word(coretx::storage::crc32(std::span{directory}.first(60)));
        std::copy(directory.begin(), directory.end(), c.bytes.begin() + md::directory_base);
        Store store{};
        store.initialize(tx);
        for (unsigned i{0}; !store.loaded() && (i < 1000); ++i) {
            tick(store);
            if (!store.loaded() && (store.editable() || store.take_changed() || store.save())) {
                return false;
            }
        }
        constexpr bool early = !fw::features::full_model_scan_on_startup;
        if (!store.loaded() || (store.background_loading() != early) || (store.busy() != early) ||
            (store.editable() == early) || !store.take_changed() ||
            (c.reads != (early ? 27 : 195)) || (store.active() != active) ||
            (store.entries()[active].bank != 1) ||
            (store.data().model.inputs[0].weight_percent.value() != 73)) {
            return false;
        }
        if (early && (store.save() || store.create(false) || store.select(active))) {
            return false;
        }
        for (unsigned i{0}; store.background_loading() && (i < 300); ++i) {
            tick(store);
            if (store.take_changed() || (store.data().model.inputs[0].weight_percent.value() != 73)) {
                return false;
            }
        }
        fw::Diagnostics diagnostics{};
        diagnostics.use_model(store.data().model);
        fw::Menu menu{};
        menu.open();
        const auto press = [&](const Key key) {
            return menu.handle(key, store, diagnostics, RadioOutput::off);
        };
        (void)press(Key::down);
        (void)press(Key::ok);
        for (std::size_t i{0}; i < fw::menu_detail::rf_row; ++i) {
            (void)press(Key::down);
        }
        (void)press(Key::ok);
        (void)press(Key::ok);
        (void)press(Key::up);
        if ((press(Key::ok) != fw::MenuCommand::output) ||
            (menu.requested_output() !=
             (fw::features::crsf ? RadioOutput::external : RadioOutput::off))) {
            return false;
        }
        if (!store.editable() || store.busy() || (c.reads != 195) || (c.writes != 0)) {
            return false;
        }
        for (const auto& entry : store.entries()) {
            if (!entry.valid || !entry.present) {
                return false;
            }
        }
    }
    return true;
}

bool background_loading_errors() {
    for (const bool future : {false, true}) {
        struct Scenario {};
        using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
        using Store = fw::ModelStorage<Test::Board>;
        Test::reset();
        auto& c = Test::context;
        md::Data data{};
        data.radio = legacy_radio;
        data.model.inputs[0].weight_percent = coretx::InputWeight::constant<73>();
        md::Record record{};
        if (!md::encode(data, 0, true, 1, record)) {
            return false;
        }
        std::copy(record.begin(), record.end(), c.bytes.begin() + md::base);
        if (!md::encode(data, 7, true, 1, record)) {
            return false;
        }
        if (future) {
            record[4] = md::format_version + 1;
            coretx::storage::detail::Writer crc{std::span{record}.last(4)};
            crc.word(coretx::storage::crc32(std::span{record}.first(md::record_size - 4)));
        } else {
            record[700] ^= 1;
        }
        std::copy(record.begin(), record.end(), c.bytes.begin() + md::base + 14 * md::record_size);
        const auto before = c.bytes;
        Store store{};
        store.initialize(tx);
        for (unsigned i{0}; !store.loaded() && (i < 1000); ++i) {
            tick(store);
        }
        if (store.take_changed() != !fw::features::full_model_scan_on_startup) {
            return false;
        }
        for (unsigned i{0}; store.background_loading() && (i < 300); ++i) {
            tick(store);
        }
        if (!store.loaded() || store.editable() || store.busy() || store.take_changed() ||
            store.save() || store.create(false) || (c.bytes != before) || (c.writes != 0) ||
            (store.data().model.inputs[0].weight_percent.value() != 73) ||
            !store.recovery_required() || (store.data().radio.receiver != legacy_radio.receiver) ||
            (store.message() !=
             (future ? coretx::ui::tr::models_version : coretx::ui::tr::models_error))) {
            return false;
        }
    }
    return true;
}

bool multiswitch_menu_persistence() {
    if constexpr (!coretx::firmware::features::multiswitch) {
        return true;
    }
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    Test::reset();
    Store store{};
    if (!boot(store)) {
        return false;
    }
    fw::Diagnostics diagnostics{};
    diagnostics.use_model(store.data().model);
    fw::Menu menu{};
    menu.open();
    const auto press = [&](const Key key) {
        (void)menu.handle(key, store, diagnostics, RadioOutput::off);
    };
    press(Key::down);
    press(Key::ok);
    for (std::size_t i{0}; i < decltype(menu)::multiswitch_row; ++i) {
        press(Key::down);
    }
    press(Key::ok);
    if (menu.screen() != fw::MenuScreen::multiswitch) {
        return false;
    }
    for (unsigned i{0}; i < coretx::multiswitch_page_count; ++i) {
        press(Key::down);
    }
    press(Key::ok);
    if (store.data().model.multiswitch_beep || (menu.screen() != fw::MenuScreen::multiswitch)) {
        return false;
    }
    press(Key::ok); // Saving must not toggle again.
    if (!settle(store) || store.data().model.multiswitch_beep) {
        return false;
    }
    press(Key::up);
    press(Key::ok);
    press(Key::ok);
    press(Key::up);
    press(Key::cancel);
    if (store.data().model.multiswitch[3].address != -1) {
        return false;
    }
    press(Key::ok);
    press(Key::up);
    press(Key::ok);
    if (!settle(store) || (store.data().model.multiswitch[3].address != 0) ||
        (diagnostics.dashboard_pages() != 3)) {
        return false;
    }
    for (unsigned i{0}; i < 9; ++i) {
        press(Key::down);
    }
    press(Key::ok);
    press(Key::up);
    press(Key::cancel);
    if (store.data().model.multiswitch[3].layout != coretx::MultiSwitchLayout::rows2_columns4) {
        return false;
    }
    press(Key::ok);
    press(Key::up);
    press(Key::ok);
    if (!settle(store) ||
        (store.data().model.multiswitch[3].layout != coretx::MultiSwitchLayout::rows2_columns2)) {
        return false;
    }
    press(Key::ok);
    press(Key::up);
    press(Key::ok);
    if (!settle(store) ||
        (store.data().model.multiswitch[3].layout != coretx::MultiSwitchLayout::rows1_columns2)) {
        return false;
    }
    press(Key::ok);
    press(Key::down);
    press(Key::ok);
    if (!settle(store)) {
        return false;
    }
    for (unsigned i{0}; i < 9; ++i) {
        press(Key::up);
    }
    press(Key::down);
    press(Key::ok); // Button 1.
    press(Key::ok); // Text.
    press(Key::up);
    press(Key::cancel);
    if (store.data().model.multiswitch[3].labels[0][0] != 0) {
        return false;
    }
    press(Key::ok);
    press(Key::up);
    press(Key::ok);
    press(Key::up);
    press(Key::ok_long);
    if (!settle(store) ||
        (store.data().model.multiswitch[3].labels[0] != coretx::MultiSwitchLabel{'A', 'A'})) {
        return false;
    }
    press(Key::down);
    press(Key::ok);
    press(Key::up);
    press(Key::ok);
    if (!settle(store) || (store.data().model.multiswitch[3].momentary != 1)) {
        return false;
    }
    auto& control = store.data().model.multiswitch[3].controls[0];
    press(Key::down); // Output: duplicates are rejected without changing the live model.
    press(Key::ok);
    press(Key::up);
    press(Key::ok);
    if (control.output() != 0) {
        return false;
    }
    {
        coretx::ui::Framebuffer display{}, expected{};
        menu.render(store, diagnostics, RadioOutput::off, display);
        expected.small_text(0, 58, coretx::ui::tr::multiswitch_duplicate);
        for (int y{58}; y < 64; ++y) {
            for (int x{0}; x < 128; ++x) {
                if (display.pixel_at(x, y) != expected.pixel_at(x, y)) {
                    std::fprintf(stderr, "MultiSwitch duplicate notice mismatch at %d,%d\n", x, y);
                    return false;
                }
            }
        }
    }
    press(Key::cancel);
    press(Key::down); // Own address 1, retaining page address 0.
    press(Key::ok);
    press(Key::up);
    press(Key::up);
    press(Key::ok);
    if (!settle(store) || (control.address() != 1)) {
        return false;
    }
    press(Key::up);
    press(Key::ok);
    press(Key::up);
    press(Key::ok);
    if (!settle(store) || (control.output() != 1)) {
        return false;
    }
    press(Key::down);
    press(Key::down); // Combined switch choice SA^.
    press(Key::ok);
    press(Key::up);
    {
        coretx::ui::Framebuffer display{}, expected{};
        menu.render(store, diagnostics, RadioOutput::off, display);
        const int y = fw::menu_detail::list_y + 3 * fw::menu_detail::row_height;
        expected.rectangle(0, y - 1, 128, fw::menu_detail::row_height);
        expected.text(101, y, "SA^", false);
        for (int row{y}; row < (y + 8); ++row) {
            for (int column{101}; column < 119; ++column) {
                if (display.pixel_at(column, row) != expected.pixel_at(column, row)) {
                    return false;
                }
            }
        }
        if (control.condition().enabled()) {
            return false;
        }
    }
    press(Key::ok);
    if (!settle(store) || !control.condition().enabled() || (control.condition().index() != 0) ||
        (control.condition().position() != coretx::SwitchPosition::up)) {
        return false;
    }
    press(Key::down);
    press(Key::ok);
    press(Key::up);
    press(Key::ok);
    if (!settle(store) || (control.condition().position() != coretx::SwitchPosition::down)) {
        return false;
    }
    press(Key::ok);
    for (unsigned i{0}; i < (coretx::switch_count * fw::menu_detail::condition_positions); ++i) {
        press(Key::up);
    }
    press(Key::cancel);
    if ((control.condition().index() != 0) ||
        (control.condition().position() != coretx::SwitchPosition::down)) {
        return false;
    }
    store.data().model.logical_switches[0].function = coretx::LogicalFunction::equal;
    if (!store.save() || !settle(store)) {
        return false;
    }
    press(Key::ok);
    for (unsigned i{0}; i < (coretx::switch_count * fw::menu_detail::condition_positions); ++i) {
        press(Key::up);
    }
    press(Key::ok);
    if (!settle(store) || (control.condition().index() != coretx::switch_count)) {
        return false;
    }
    const auto negated_logical = [&control] {
        return (control.condition().index() == coretx::switch_count) &&
               (control.condition().position() == coretx::SwitchPosition::down) &&
               control.condition().inverted();
    };
    press(Key::ok);
    for (unsigned i{0}; i < (2 * coretx::switch_count * fw::menu_detail::condition_positions); ++i) {
        press(Key::down); // "!L1" is the last negated choice; reopening Switch must retain it.
    }
    press(Key::ok);
    if (!settle(store) || !negated_logical()) {
        return false;
    }
    {
        auto overview = menu;
        (void)overview.handle(Key::cancel, store, diagnostics, RadioOutput::off);
        coretx::ui::Framebuffer display{}, expected{};
        overview.render(store, diagnostics, RadioOutput::off, display);
        const auto y = fw::menu_detail::list_y + fw::menu_detail::row_height;
        expected.rectangle(0, y - 1, 128, fw::menu_detail::row_height);
        expected.text(1, y, "2@1", false);
        for (int row{y}; row < (y + 8); ++row) {
            for (int column{1}; column < 19; ++column) {
                if (display.pixel_at(column, row) != expected.pixel_at(column, row)) {
                    std::fprintf(stderr, "MultiSwitch target column mismatch at %d,%d\n", column,
                                 row);
                    return false;
                }
            }
        }
    }
    press(Key::ok);
    press(Key::ok);
    if (!settle(store) || !negated_logical()) {
        return false;
    }
    press(Key::cancel);
    press(Key::cancel);
    press(Key::cancel);
    for (std::size_t i{0}; i < decltype(menu)::crsf_dashboard_row; ++i) {
        press(Key::down);
    }
    press(Key::ok);
    if (!settle(store) || !store.data().model.crsf_dashboard ||
        (diagnostics.dashboard_pages() != 4)) {
        return false;
    }
    Store reboot{};
    if (!boot(reboot) || (reboot.data().model.multiswitch != store.data().model.multiswitch) ||
        !reboot.data().model.crsf_dashboard || reboot.data().model.multiswitch_beep) {
        return false;
    }
    if (!reboot.create(true) || !settle(reboot) ||
        (reboot.data().model.multiswitch[3].momentary != 1) || reboot.data().model.multiswitch_beep) {
        return false;
    }
    return reboot.create(false) && settle(reboot) && !reboot.data().model.crsf_dashboard &&
           reboot.data().model.multiswitch_beep &&
           (reboot.data().model.multiswitch == std::array<coretx::MultiSwitchPage, 4>{});
}

constexpr bool multiswitch_condition_choices() {
    fw::Diagnostics diagnostics{};
    auto model = fw::diagnostic_model;
    model.logical_switches[0].function = coretx::LogicalFunction::greater;
    diagnostics.use_model(model);
    coretx::InputSetup setup{};
    setup.modes.fill(coretx::InputMode::off);
    setup.modes[0] = coretx::InputMode::six_position;
    setup.modes[2] = coretx::InputMode::three_position;
    if (!diagnostics.set_input_setup(setup)) {
        return false;
    }
    int choice = 0;
    const auto step = [&](const int direction) constexpr {
        choice = fw::menu_detail::change_condition(choice, direction, diagnostics);
        return fw::menu_detail::select_condition(choice);
    };
    for (int position{2}; position <= 7; ++position) {
        const auto condition = step(1);
        if (!condition.enabled() || condition.inverted() || (condition.index() != 0) ||
            (static_cast<int>(condition.position()) != position)) {
            return false;
        }
    }
    for (int position{-1}; position <= 1; ++position) {
        const auto condition = step(1);
        if ((condition.index() != 2) || (static_cast<int>(condition.position()) != position)) {
            return false;
        }
    }
    // Logical switches only offer "L1"; the negation lies below "off".
    const auto logical = step(1);
    if ((logical.index() != coretx::switch_count) ||
        (logical.position() != coretx::SwitchPosition::down) || logical.inverted()) {
        return false;
    }
    const auto last = choice;
    (void)step(1);
    if (choice != last) {
        return false;
    }
    for (unsigned i{0}; i < 10; ++i) {
        (void)step(-1);
    }
    if (choice != 0) {
        return false;
    }
    const auto negated = step(-1);
    if (!negated.inverted() || (negated.index() != 0) ||
        (negated.position() != coretx::SwitchPosition::pos1)) {
        return false;
    }
    for (unsigned i{0}; i < 9; ++i) {
        (void)step(-1);
    }
    const auto negated_logical = fw::menu_detail::select_condition(choice);
    if ((negated_logical.index() != coretx::switch_count) || !negated_logical.inverted() ||
        (negated_logical.position() != coretx::SwitchPosition::down) ||
        (fw::menu_detail::change_condition(choice, -1, diagnostics) != choice)) {
        return false;
    }
    setup.modes.fill(coretx::InputMode::off);
    model.logical_switches[0].function = coretx::LogicalFunction::disabled;
    return diagnostics.set_input_setup(setup) &&
           (fw::menu_detail::change_condition(0, 1, diagnostics) == 0) &&
           (fw::menu_detail::change_condition(0, -1, diagnostics) == 0);
}

bool dashboard_feature_gates() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    Test::reset();
    Store store{};
    if (!boot(store)) {
        return false;
    }
    store.data().model.crsf_dashboard = true;
    store.data().model.multiswitch[0].address = 42;
    fw::Diagnostics diagnostics{};
    diagnostics.use_model(store.data().model);
    const auto expected = fw::Diagnostics::page_count +
                          (coretx::firmware::features::crsf ? 1U : 0U) +
                          (coretx::firmware::features::multiswitch ? 1U : 0U);
    if (diagnostics.dashboard_pages() != expected) {
        return false;
    }
    fw::Menu menu{};
    menu.open();
    const auto press = [&](const Key key) {
        (void)menu.handle(key, store, diagnostics, RadioOutput::off);
    };
    press(Key::down);
    press(Key::ok);
    {
        namespace tr = coretx::ui::tr;
        constexpr std::array labels{tr::menu_inputs, tr::menu_trims, tr::menu_curves,
                                    tr::menu_logical};
        coretx::ui::Framebuffer display{}, expected{};
        menu.render(store, diagnostics, RadioOutput::off, display);
        for (std::size_t row{0}; row < labels.size(); ++row) {
            fw::menu_detail::row(expected, row, 0, 0, labels[row]);
        }
        constexpr int first_y = fw::menu_detail::list_y - 1;
        constexpr int end_y = first_y + static_cast<int>(labels.size()) * fw::menu_detail::row_height;
        for (int y = first_y; y < end_y; ++y) {
            for (int x = 0; x < coretx::ui::Framebuffer::width; ++x) {
                if (display.pixel_at(x, y) != expected.pixel_at(x, y)) return false;
            }
        }
    }
    for (std::size_t i{0}; i < fw::menu_detail::trim_row; ++i) {
        press(Key::down);
    }
    press(Key::ok);
    if (menu.screen() != fw::MenuScreen::trims) {
        return false;
    }
    press(Key::cancel);
    const auto destination =
        coretx::firmware::features::crsf ? decltype(menu)::crsf_dashboard_row
                                        : fw::menu_detail::logical_row;
    for (std::size_t i{0}; i < destination; ++i) {
        press(Key::down);
    }
    press(Key::ok);
    if constexpr (coretx::firmware::features::crsf) {
        return (menu.screen() == fw::MenuScreen::setup) && !store.data().model.crsf_dashboard &&
               settle(store);
    } else {
        return (menu.screen() == fw::MenuScreen::logical_switches) &&
               store.data().model.crsf_dashboard;
    }
}

bool dashboard_and_logical_menu_persistence() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    Test::reset();
    Store store{};
    if (!boot(store)) {
        return false;
    }
    fw::Diagnostics diagnostics{};
    diagnostics.use_model(store.data().model);
    fw::Menu menu{};
    menu.open();
    const auto press = [&](const Key key) {
        (void)menu.handle(key, store, diagnostics, RadioOutput::off);
    };
    press(Key::down); // Model setup.
    press(Key::ok);
    for (std::size_t i{0}; i < decltype(menu)::dashboard_row; ++i) {
        press(Key::down);
    }
    press(Key::ok);
    if (menu.screen() != fw::MenuScreen::dashboard_channels) {
        return false;
    }
    press(Key::ok);
    for (int i{0}; i < 15; ++i) {
        press(Key::up);
    }
    press(Key::cancel);
    if (store.data().model.dashboard_channels[0] != 1) {
        return false;
    }
    press(Key::ok);
    for (int i{0}; i < 15; ++i) {
        press(Key::up);
    }
    press(Key::ok);
    if (!settle(store) || (store.data().model.dashboard_channels[0] != 16)) {
        return false;
    }
    press(Key::down);
    press(Key::ok);
    press(Key::down);
    press(Key::down);
    press(Key::ok);
    if (!settle(store) || (store.data().model.dashboard_channels[1] != 0)) {
        return false;
    }
    press(Key::cancel);
    for (std::size_t i{0}; i < fw::menu_detail::logical_row; ++i) {
        press(Key::down);
    }
    press(Key::ok);
    press(Key::ok);
    if (menu.screen() != fw::MenuScreen::logical_editor) {
        return false;
    }
    press(Key::ok);
    for (int i{0}; i < 10; ++i) {
        press(Key::up); // SRFF.
    }
    press(Key::ok);
    press(Key::down);
    press(Key::ok);
    press(Key::up); // A = SAv.
    press(Key::ok);
    press(Key::down);
    press(Key::ok);
    for (int i{0}; i < 3; ++i) {
        press(Key::up); // B = SBv.
    }
    press(Key::ok_long);
    if (!settle(store) || (menu.screen() != fw::MenuScreen::logical_switches) ||
        (store.data().model.logical_switches[0].function != coretx::LogicalFunction::srff)) {
        return false;
    }
    // Draft cycles must not enter the model or EEPROM.
    press(Key::ok);
    press(Key::down);
    press(Key::ok);
    auto choice = coretx::ui::detail::condition_choice(
        {true, 0, coretx::SwitchPosition::down});
    const auto choices = fw::menu_detail::switch_choices(diagnostics);
    do {
        press(Key::up);
        choice = coretx::ui::detail::step_condition(choice, 1, choices,
                                                    coretx::condition_count + 1);
    } while (coretx::ui::detail::select_condition(choice).index() != coretx::switch_count);
    press(Key::ok_long);
    if ((menu.screen() != fw::MenuScreen::logical_editor) ||
        (store.data().model.logical_switches[0].a != 0) || store.busy()) {
        return false;
    }
    press(Key::cancel_long);
    Store reboot{};
    if (!boot(reboot) || (reboot.data().model.dashboard_channels[0] != 16) ||
        (reboot.data().model.dashboard_channels[1] != 0) ||
        (reboot.data().model.logical_switches[0].b != 1)) {
        return false;
    }
    coretx::Controls controls{};
    coretx::LogicalState live{};
    controls.switches[0] = coretx::SwitchPosition::down;
    (void)coretx::evaluate(reboot.data().model, controls, live);
    controls.switches[0] = coretx::SwitchPosition::up;
    if ((live.latches != 1) ||
        ((coretx::evaluate(reboot.data().model, controls).frame.logical.active & 1U) != 0)) {
        return false;
    }
    if (!reboot.create(true) || !settle(reboot) ||
        (reboot.data().model.logical_switches[0].function != coretx::LogicalFunction::srff) ||
        (reboot.data().model.dashboard_channels[0] != 16)) {
        return false;
    }
    if (!reboot.create(false) || !settle(reboot) ||
        (reboot.data().model.logical_switches[0].function != coretx::LogicalFunction::disabled) ||
        (reboot.data().model.dashboard_channels[0] != 1)) {
        return false;
    }
    return reboot.select(0) && settle(reboot) && (reboot.data().model.dashboard_channels[0] == 16);
}

bool logical_threshold_percentages() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    struct Case {
        std::int16_t stored;
        int displayed;
        Key direction;
        std::int16_t edited;
    };
    for (const auto scenario :
         {Case{53, 5, Key::up, 61}, Case{-53, -5, Key::down, -61}, Case{1023, 100, Key::down, 1014},
          Case{-1023, -100, Key::up, -1014}}) {
        Test::reset();
        Store store{};
        if (!boot(store)) {
            return false;
        }
        store.data().model.logical_switches[0].function = coretx::LogicalFunction::greater;
        store.data().model.logical_switches[0].threshold = scenario.stored;
        if (!store.save() || !settle(store)) {
            return false;
        }
        fw::Diagnostics diagnostics{};
        diagnostics.use_model(store.data().model);
        fw::Menu menu{};
        menu.open();
        const auto press = [&](const Key key) {
            (void)menu.handle(key, store, diagnostics, RadioOutput::off);
        };
        press(Key::down);
        press(Key::ok);
        for (std::size_t i{0}; i < fw::menu_detail::logical_row; ++i) {
            press(Key::down);
        }
        press(Key::ok);
        const auto threshold = [&] {
            press(Key::ok);
            for (int i{0}; i < 3; ++i) {
                press(Key::down);
            }
        };
        threshold();
        coretx::ui::Framebuffer display{}, expected{};
        menu.render(store, diagnostics, RadioOutput::off, display);
        expected.rectangle(0, 41, 128, 10);
        expected.number(127, 42, scenario.displayed, false);
        for (int y{42}; y < 51; ++y) {
            for (int x{104}; x < 128; ++x) {
                if (display.pixel_at(x, y) != expected.pixel_at(x, y)) {
                    return false;
                }
            }
        }
        press(Key::ok);
        press(Key::ok);
        press(Key::ok_long);
        if (!settle(store) || store.data().model.logical_switches[0].threshold != scenario.stored) {
            return false;
        }
        threshold();
        press(Key::ok);
        press(scenario.direction);
        press(Key::cancel);
        press(Key::ok_long);
        if (!settle(store) || store.data().model.logical_switches[0].threshold != scenario.stored) {
            return false;
        }
        threshold();
        press(Key::ok);
        press(scenario.direction);
        press(Key::ok_long);
        if (!settle(store) || store.data().model.logical_switches[0].threshold != scenario.edited) {
            return false;
        }
        Store reboot{};
        if (!boot(reboot) || reboot.data().model.logical_switches[0].threshold != scenario.edited) {
            return false;
        }
    }
    return true;
}

bool model_management() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    Test::reset();
    auto& c = Test::context;
    std::fill_n(c.bytes.begin(), 2176, 0x5A);
    auto legacy = fw::diagnostic_model;
    legacy.inputs[0].weight_percent = coretx::InputWeight::constant<73>();
    Store store{};
    if (!boot(store, legacy) || (store.active() != 0) || !store.entries()[0].present ||
        (store.data().model.inputs[0].weight_percent.value() != 73) ||
        (store.data().radio != legacy_radio)) {
        return false;
    }
    if (!store.create(false) || !settle(store) || (store.active() != 1) ||
        (store.data().model.inputs.size() != 4) || (store.data().radio.receiver.value != 0) ||
        (store.data().radio.channel_mode != ChannelMode::extended16)) {
        return false;
    }
    store.data().radio.receiver = {0x10203040};
    store.data().baud_index = 4;
    if (!store.save() || !settle(store) || !store.select(0) || !settle(store) ||
        (store.data().radio != legacy_radio)) {
        return false;
    }
    if (!store.create(true, 1) || !settle(store) || (store.active() != 2) ||
        (store.data().radio.receiver.value != 0x10203040) || (store.data().baud_index != 4)) {
        return false;
    }
    const md::Name name{'G', 'l', 'i', 'd', 'e', 'r'};
    if (!store.rename(1, name) || !settle(store) || (store.active() != 2) ||
        (store.entries()[1].name != name)) {
        return false;
    }
    if (store.erase(2) || !store.erase(0) || !settle(store) || store.entries()[0].present) {
        return false;
    }
    if (!store.create(false) || !settle(store) || (store.active() != 0)) {
        return false;
    }
    for (int i{0}; i < 5; ++i) {
        if (!store.create(false) || !settle(store)) {
            return false;
        }
    }
    if (store.create(false)) {
        return false;
    }
    struct rebootScenario {};
    using rebootTest = coretx::test::FakeApplication<rebootScenario, Context, Memory>;
    rebootTest::reset();
    rebootTest::context.bytes = c.bytes;
    fw::ModelStorage<rebootTest::Board> reboot{};
    if (!boot(reboot) || (reboot.active() != store.active()) ||
        (reboot.entries()[1].name != name) || !reboot.select(1) || !settle(reboot) ||
        (reboot.data().radio.receiver.value != 0x10203040) || (reboot.data().baud_index != 4)) {
        return false;
    }
    return std::all_of(c.bytes.begin(), c.bytes.begin() + 2176, [](auto b) { return b == 0x5A; });
}

bool interrupted_journals() {
    for (int operation{0}; operation < 3; ++operation) {
        struct Scenario {};
        using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
        using Store = fw::ModelStorage<Test::Board>;
        Test::reset();
        auto& c = Test::context;
        Store store{};
        if (!boot(store)) {
            return false;
        }
        if (operation == 0) {
            store.data().model.inputs[0].weight_percent = coretx::InputWeight::constant<61>();
            store.data().model.dashboard_channels[0] = 16;
            store.data().model.logical_switches[0].function = coretx::LogicalFunction::srff;
            if (!store.save()) {
                return false;
            }
        } else if (operation == 1) {
            if (!store.create(false)) {
                return false;
            }
        } else {
            if (!store.create(false) || !settle(store) || !store.select(0)) {
                return false;
            }
        }
        if (operation < 2) {
            for (int i{0}; i < 10; ++i) {
                tick(store);
            }
        } else {
            // Target record has been loaded; interrupt directory commit after invalidation.
            for (int i{0}; i < 13; ++i) {
                tick(store);
            }
        }
        struct rebootScenario {};
        using rebootTest = coretx::test::FakeApplication<rebootScenario, Context, Memory>;
        rebootTest::reset();
        rebootTest::context.bytes = c.bytes;
        fw::ModelStorage<rebootTest::Board> reboot{};
        if (!boot(reboot) || (reboot.active() != (operation == 2 ? 1U : 0U)) ||
            ((operation == 0) && (reboot.data().model.inputs[0].weight_percent.value() != 100)) ||
            ((operation == 0) && ((reboot.data().model.dashboard_channels[0] != 1) ||
                                  (reboot.data().model.logical_switches[0].function !=
                                   coretx::LogicalFunction::disabled))) ||
            ((operation == 1) && reboot.entries()[1].present)) {
            return false;
        }
    }
    return true;
}

bool failures_and_wrap() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    Test::reset();
    auto& c = Test::context;
    Store store{};
    if (!boot(store)) {
        return false;
    }
    store.data().model.inputs[0].weight_percent = coretx::InputWeight::constant<42>();
    c.corrupt_verify = true;
    if (!store.save()) {
        return false;
    }
    for (int i{0}; i < 100; ++i) {
        tick(store);
    }
    if (store.editable() || store.save() || (store.message()[0] == 0)) {
        return false;
    }
    struct WrappedScenario {};
    using WrappedTest = coretx::test::FakeApplication<WrappedScenario, Context, Memory>;
    using WrappedStore = fw::ModelStorage<WrappedTest::Board>;
    WrappedTest::reset();
    auto& wrapped = WrappedTest::context;
    md::Data data{};
    data.radio = legacy_radio;
    md::Record old{}, current{};
    if (!md::encode(data, 0, true, 0xFFFFFFFF, old)) {
        return false;
    }
    data.baud_index = 5;
    if (!md::encode(data, 0, true, 0, current)) {
        return false;
    }
    std::copy(old.begin(), old.end(), wrapped.bytes.begin() + md::base);
    std::copy(current.begin(), current.end(), wrapped.bytes.begin() + md::base + md::record_size);
    WrappedStore resumed{};
    if (!boot(resumed) || (resumed.data().baud_index != 5)) {
        return false;
    }
    current[4] = md::format_version + 1;
    coretx::storage::detail::Writer checksum{std::span{current}.last(4)};
    checksum.word(coretx::storage::crc32(std::span{current}.first(md::record_size - 4)));
    std::copy(current.begin(), current.end(), wrapped.bytes.begin() + md::base + md::record_size);
    const auto before = wrapped.bytes;
    WrappedStore newer{};
    newer.initialize(tx);
    (void)settle(newer);
    return !newer.editable() && !newer.save() && (before == wrapped.bytes);
}

bool queued_save_and_directory_version() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    Test::reset();
    auto& c = Test::context;
    Store store{};
    if (!boot(store)) {
        return false;
    }
    store.data().radio.receiver = {0x10203040};
    if (!store.save()) {
        return false;
    }
    for (int i{0}; i < 6; ++i) {
        tick(store);
    }
    store.data().radio.receiver = {0x11223344};
    if (!store.save() || !settle(store)) {
        return false;
    }
    struct rebootScenario {};
    using rebootTest = coretx::test::FakeApplication<rebootScenario, Context, Memory>;
    rebootTest::reset();
    rebootTest::context.bytes = c.bytes;
    fw::ModelStorage<rebootTest::Board> reboot{};
    if (!boot(reboot) || (reboot.data().radio.receiver.value != 0x11223344)) {
        return false;
    }
    // Future directory versions may also increase the number of model slots.
    std::array<std::uint8_t, 64> directory{};
    directory.fill(0xFF);
    coretx::storage::detail::Writer out{directory};
    out.word(md::directory_magic);
    out.field(std::uint8_t{2});
    out.field(std::uint8_t{20});
    out.word(std::uint32_t{9});
    coretx::storage::detail::Writer crc{std::span{directory}.last(4)};
    crc.word(coretx::storage::crc32(std::span{directory}.first(60)));
    std::copy(directory.begin(), directory.end(), c.bytes.begin() + md::directory_base);
    const auto before = c.bytes;
    Store future{};
    future.initialize(tx);
    (void)settle(future);
    return !future.editable() && !future.save() && future.can_initialize() && (before == c.bytes);
}

bool trim_menu_persistence() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    Test::reset();
    Store store{};
    if (!boot(store)) {
        return false;
    }
    fw::Diagnostics diagnostics{};
    diagnostics.use_model(store.data().model);
    fw::Menu menu{};
    menu.open();
    const auto press = [&](Key key, RadioOutput output = coretx::firmware::features::secure_ui
                                                             ? RadioOutput::off
                                                             : RadioOutput::external) {
        (void)menu.handle(key, store, diagnostics, output);
    };
    press(Key::down);
    press(Key::ok);
    for (std::size_t i{0}; i < fw::menu_detail::trim_row; ++i) {
        press(Key::down);
    }
    press(Key::ok);
    if (menu.screen() != fw::MenuScreen::trims) {
        return false;
    }
    if constexpr (!coretx::firmware::features::i6s) {
        if constexpr (coretx::firmware::features::secure_ui) {
            press(Key::ok, RadioOutput::external);
            if (store.data().model.trim_switches != 0) {
                return false;
            }
        }
        press(Key::ok);
        press(Key::up);
        press(Key::cancel);
        if (store.data().model.trim_switches != 0) {
            return false;
        }
        press(Key::ok);
        press(Key::up);
        press(Key::ok);
        if (!settle(store) || (store.data().model.trim_switches != 1)) {
            return false;
        }
        press(Key::down);
    }
    press(Key::ok, RadioOutput::external);
    for (unsigned i{0}; i < 10; ++i) {
        press(Key::up, RadioOutput::external);
    }
    press(Key::ok, RadioOutput::external);
    if (!settle(store)) {
        return false;
    }
    Store reboot{};
    return boot(reboot) && (reboot.data().model.trims[0].value() == 10) &&
           (reboot.data().model.trim_switches == (coretx::firmware::features::i6s ? 0 : 1));
}

bool rf_ui_interlocks() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    Test::reset();
    fw::ModelStorage<Test::Board> store{};
    if (!boot(store)) {
        return false;
    }
    fw::Diagnostics diagnostics{};
    diagnostics.use_model(store.data().model);
    for (const auto output : {RadioOutput::off, RadioOutput::internal, RadioOutput::external}) {
        const bool allowed = !coretx::firmware::features::secure_ui || (output == RadioOutput::off);
        for (const auto& [row, command] :
             {std::pair{0U, fw::MenuCommand::input_setup},
              std::pair{1U, fw::MenuCommand::calibrate}}) {
            fw::Menu menu{};
            menu.open();
            const auto press = [&](const Key key) {
                return menu.handle(key, store, diagnostics, output);
            };
            (void)press(Key::down);
            (void)press(Key::down);
            (void)press(Key::ok);
            for (unsigned i{0}; i < row; ++i) {
                (void)press(Key::down);
            }
            if (press(Key::ok) != (allowed ? command : fw::MenuCommand::none)) {
                return false;
            }
        }
        if constexpr (fw::features::crsf) {
            fw::Menu menu{};
            menu.open();
            const auto press = [&](const Key key) {
                return menu.handle(key, store, diagnostics, output);
            };
            (void)press(Key::down);
            (void)press(Key::down);
            (void)press(Key::ok);
            for (std::size_t row{0}; row < fw::menu_detail::external_module_polarity_row; ++row) {
                (void)press(Key::down);
            }
            (void)press(Key::ok);
            if (menu.editing() != (output == RadioOutput::off)) {
                return false;
            }
            if (menu.editing()) {
                (void)press(Key::up);
                if (press(Key::ok) != fw::MenuCommand::external_module_polarity ||
                    menu.requested_module_positive() == fw::input_profile.external_module_active_high) {
                    return false;
                }
            }
            for (auto row = fw::menu_detail::external_module_polarity_row;
                 row < fw::menu_detail::crsf_baud_row; ++row) {
                (void)press(Key::down);
            }
            (void)press(Key::ok);
            if (menu.editing() != (output == RadioOutput::off)) {
                return false;
            }
            if (menu.editing()) {
                (void)press(Key::up);
                if (press(Key::ok) != fw::MenuCommand::baud || menu.requested_baud() != 2) {
                    return false;
                }
            }
        }
        if constexpr (fw::features::a7105) {
            fw::Menu menu{};
            menu.open();
            const auto press = [&](const Key key) {
                return menu.handle(key, store, diagnostics, output);
            };
            (void)press(Key::down);
            (void)press(Key::ok);
            for (std::size_t i{0}; i < fw::menu_detail::rf_row; ++i) {
                (void)press(Key::down);
            }
            (void)press(Key::ok);
            (void)press(Key::down);
            (void)press(Key::ok);
            if (press(Key::ok) != (allowed ? fw::MenuCommand::format : fw::MenuCommand::none)) {
                return false;
            }
        }
    }
    if constexpr (fw::features::a7105) {
        for (const auto configured :
             {RadioOutput::internal, RadioOutput::external, RadioOutput::off}) {
            store.data().radio.output = configured;
            fw::Menu menu{};
            menu.open();
            for (const auto key : {Key::down, Key::ok}) {
                (void)menu.handle(key, store, diagnostics, RadioOutput::off);
            }
            for (std::size_t i{0}; i < fw::menu_detail::rf_row; ++i) {
                (void)menu.handle(Key::down, store, diagnostics, RadioOutput::off);
            }
            for (const auto key : {Key::ok, Key::down, Key::down}) {
                (void)menu.handle(key, store, diagnostics, RadioOutput::off);
            }
            const auto command = menu.handle(Key::ok, store, diagnostics, RadioOutput::off);
            if ((command == fw::MenuCommand::bind) != (configured == RadioOutput::internal)) {
                return false;
            }
        }
    }
    fw::Menu menu{};
    menu.open();
    for (const auto key : {Key::ok, Key::ok, Key::down}) {
        (void)menu.handle(key, store, diagnostics, RadioOutput::internal);
    }
    (void)menu.handle(Key::ok, store, diagnostics, RadioOutput::internal);
    if constexpr (coretx::firmware::features::secure_ui) {
        return !store.busy() && !store.entries()[1].present;
    } else {
        return settle(store) && store.entries()[1].present;
    }
}

bool initialize_foreign_memory() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    Test::reset();
    auto& c = Test::context;
    std::fill(c.bytes.begin() + md::base, c.bytes.begin() + md::directory_base + 128, 0);
    const auto prefix = c.bytes;
    Store store{};
    store.initialize(tx);
    (void)settle(store);
    if (store.editable() || !store.can_initialize() || !store.initialize_models() ||
        !settle(store) || (store.data().radio.output != RadioOutput::off) ||
        !store.entries()[0].present) {
        return false;
    }
    struct restoredScenario {};
    using restoredTest = coretx::test::FakeApplication<restoredScenario, Context, Memory>;
    restoredTest::reset();
    restoredTest::context.bytes = c.bytes;
    fw::ModelStorage<restoredTest::Board> restored{};
    return boot(restored) && (restored.active() == 0) &&
           std::equal(c.bytes.begin(), c.bytes.begin() + 2176, prefix.begin()) &&
           (restored.data().radio.receiver.value == 0) && (restored.data().model.mixes.size() == 4);
}

bool interrupted_model_reset() {
    for (const unsigned cut : {1U, 2U, 5U, 50U, 400U, 440U, 450U, 470U}) {
        struct Scenario {};
        using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
        using Store = fw::ModelStorage<Test::Board>;
        Test::reset();
        auto& c = Test::context;
        std::fill(c.bytes.begin(), c.bytes.begin() + md::base, 0x37);
        std::fill(c.bytes.begin() + md::base, c.bytes.begin() + md::directory_base, 0x55);
        const auto before = c.bytes;
        Store store{};
        store.initialize(tx);
        (void)settle(store);
        if (!store.can_initialize() || !store.initialize_models()) {
            return false;
        }
        for (unsigned i{0}; i < cut; ++i) {
            tick(store);
        }
        const bool marked = std::any_of(c.bytes.begin() + fw::model_migration::address,
                                        c.bytes.begin() + fw::model_migration::address +
                                            fw::model_migration::record_size,
                                        [](const auto b) { return b != 0xFF; });
        const auto interrupted = c.bytes;
        Store reboot{};
        reboot.initialize(tx);
        (void)settle(reboot);
        if (marked) {
            if (reboot.editable() || !reboot.recovery_required() || reboot.save() ||
                (c.bytes != interrupted) || !reboot.initialize_models() || !settle(reboot)) {
                return false;
            }
        } else if (!reboot.editable()) {
            return false;
        }
        if ((reboot.data().model.mixes.size() != 4) ||
            (reboot.data().radio.output != RadioOutput::off) ||
            (reboot.data().radio.receiver.value != 0) ||
            !std::equal(c.bytes.begin(), c.bytes.begin() + md::base, before.begin())) {
            return false;
        }
    }
    return true;
}

bool pending_migration_blocks_models() {
    for (unsigned variant{0}; variant < 3; ++variant) {
        struct Scenario {};
        using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
        Test::reset();
        auto& c = Test::context;
        fw::ModelStorage<Test::Board> initial{};
        if (!boot(initial)) {
            return false;
        }
        md::Data data{};
        data.radio = legacy_radio;
        md::Record record{};
        if (!md::encode(data, 0, true, 0, record)) {
            return false;
        }
        std::copy(record.begin(), record.end(), c.bytes.begin() + md::base);
        fw::model_migration::Record marker{};
        fw::model_migration::encode(variant == 0 ? fw::model_migration::Kind::conversion
                                                 : fw::model_migration::Kind::reset,
                                    md::format_version, marker);
        if (variant == 2) {
            marker[0] = 0; // A torn marker must also block startup, without guessing its meaning.
        }
        std::copy(marker.begin(), marker.end(), c.bytes.begin() + fw::model_migration::address);
        const auto before = c.bytes;
        fw::ModelStorage<Test::Board> store{};
        store.initialize(tx);
        (void)settle(store);
        if (store.editable() || !store.recovery_required() || store.take_changed() ||
            store.save() || (c.bytes != before)) {
            return false;
        }
        if constexpr (fw::features::storage_converter) {
            if (variant == 0) {
                if (!store.can_convert() || !store.convert_models() || !settle(store) ||
                    !store.editable()) {
                    return false;
                }
            } else if (store.can_convert()) {
                return false;
            }
        } else if (store.message() != coretx::ui::tr::models_migration) {
            return false;
        }
    }
    return true;
}

bool fixed_sticks() {
    fw::Diagnostics diagnostics{};
    coretx::ControlSetup setup{};
    for (auto& axis : setup.calibration) {
        axis = {0, 2048, 4095};
    }
    setup.mapping[0].reversed = setup.mapping[1].reversed = true;
    if (!diagnostics.restore_calibration(setup)) {
        return false;
    }
    fw::StockSamples samples{};
    samples.fill(2048);
    samples[0] = 0;
    samples[2] = 4095;
    samples[3] = 1024;
    diagnostics.observe(samples, coretx::TimestampUs{100});
    constexpr std::array<std::int16_t, 4> expected{1024, 0, 1024, -512};
    setup.mapping[1] = {2, false};
    setup.mapping[2] = {1, true};
    if (!diagnostics.restore_calibration(setup) ||
        !std::equal(expected.begin(), expected.end(),
                    diagnostics.prepared().controls.analogs.begin())) {
        return false;
    }
    setup.mapping[0] = setup.mapping[1];
    return !fw::Diagnostics::valid_setup(setup);
}

bool menu_scrolling() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    Test::reset();
    Store store{};
    if (!boot(store)) {
        return false;
    }
    fw::Diagnostics diagnostics{};
    fw::Menu menu{};
    menu.open();
    const auto press = [&](const Key key) {
        (void)menu.handle(key, store, diagnostics, RadioOutput::off);
    };
    press(Key::ok);
    press(Key::ok);
    for (int i{0}; i < 4; ++i) {
        press(Key::down);
    }
    coretx::ui::Framebuffer display{}, expected{};
    menu.render(store, diagnostics, RadioOutput::off, display);
    expected.rectangle(0, 41, 128, 10);
    expected.text(1, 42, coretx::ui::tr::menu_delete, false);
    for (int y{41}; y < 51; ++y) {
        for (int x{0}; x < 128; ++x) {
            if (display.pixel_at(x, y) != expected.pixel_at(x, y)) {
                return false;
            }
        }
    }
    return true;
}

bool editor_activity_markers() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    Test::reset();
    Store store{};
    if (!boot(store)) {
        return false;
    }
    auto& model = store.data().model;
    model = {};
    model.inputs.resize<2>();
    model.mixes.resize<2>();
    model.inputs[0].condition = model.mixes[0].condition = {true, 0, coretx::SwitchPosition::down};
    fw::Diagnostics diagnostics{};
    coretx::ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    setup.mapping[0].reversed = setup.mapping[1].reversed = true;
    if (!diagnostics.restore_calibration(setup)) {
        return false;
    }
    diagnostics.use_model(model);
    fw::StockSamples samples{};
    samples.fill(2048);
    coretx::TimestampUs now{1000};
    for (const auto input : {true, false}) {
        fw::Menu menu{};
        menu.open();
        const auto press = [&](const Key key) {
            (void)menu.handle(key, store, diagnostics, RadioOutput::off);
        };
        press(Key::down);
        press(Key::ok);
        for (std::size_t i{0}; !input && i < fw::menu_detail::mixes_row; ++i) {
            press(Key::down);
        }
        press(Key::ok);
        for (const auto selected : {0, 1}) {
            if (selected == 1) {
                press(Key::down);
            }
            for (const auto down : {false, true}) {
                samples[fw::switch_indices[0]] = down ? 4095 : 0;
                diagnostics.observe(samples, now);
                now = now + coretx::DurationUs{25'000};
                diagnostics.observe(samples, now);
                now = now + coretx::DurationUs{25'000};
                coretx::ui::Framebuffer display{};
                menu.render(store, diagnostics, RadioOutput::off, display);
                for (int row{0}; row < 2; ++row) {
                    const int y = 12 + row * 10;
                    const bool ink = row != selected;
                    const bool active = row == 0 ? down : input ? !down : true;
                    if (display.pixel_at(0, y + 2) != ink ||
                        display.pixel_at(1, y + 4) != (active ? ink : !ink) ||
                        display.pixel_at(4, y - 1) != !ink) {
                        return false;
                    }
                }
            }
        }
    }
    return true;
}

bool editor_navigation() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    Test::reset();
    Store store{};
    if (!boot(store)) {
        return false;
    }
    fw::Diagnostics diagnostics{};
    coretx::ControlSetup setup{};
    for (auto& axis : setup.calibration) {
        axis = {0, 2048, 4095};
    }
    setup.mapping[0].reversed = setup.mapping[1].reversed = true;
    if (!diagnostics.restore_calibration(setup)) {
        return false;
    }
    diagnostics.use_model(store.data().model);
    fw::StockSamples samples{};
    samples.fill(2048);
    samples[0] = 0;
    diagnostics.observe(samples, coretx::TimestampUs{1000});
    const auto initial = diagnostics.evaluation().frame.channels[0];
    fw::Menu menu{};
    menu.open();
    coretx::ui::Framebuffer root{};
    menu.render(store, diagnostics, RadioOutput::off, root);
    const auto press = [&](const Key key) {
        (void)menu.handle(key, store, diagnostics, RadioOutput::off);
    };
    press(Key::down);
    press(Key::ok);
    press(Key::ok);
    press(Key::ok);
    press(Key::down);
    press(Key::down);
    press(Key::ok);
    press(Key::down);
    if ((store.data().model.inputs[0].weight_percent.value() != 99) ||
        (diagnostics.evaluation().frame.channels[0] == initial)) {
        return false;
    }
    press(Key::cancel_long);
    if (menu.visible() || (store.data().model.inputs[0].weight_percent.value() != 100) ||
        (diagnostics.evaluation().frame.channels[0] != initial)) {
        return false;
    }
    menu.open();
    press(Key::down);
    press(Key::ok);
    press(Key::ok);
    press(Key::ok_long);
    press(Key::down);
    press(Key::ok);
    if ((store.data().model.inputs.size() != 7) || !settle(store)) {
        return false;
    }
    coretx::ui::Framebuffer display{};
    menu.render(store, diagnostics, RadioOutput::off, display);
    if ((display.character_width() != 6) || (display.character_height() != 10)) {
        return false;
    }
    press(Key::cancel_long);
    menu.open();
    press(Key::ok);
    press(Key::ok);
    const auto active = store.active();
    (void)menu.handle(Key::ok, store, diagnostics, RadioOutput::internal);
    if ((store.active() != active) || store.busy()) {
        return false;
    }
    coretx::ui::Framebuffer upper{}, lower{};
    upper.compact();
    lower.compact();
    upper.text(0, 0, "ABC");
    lower.text(0, 0, "abc");
    if (upper.bytes() == lower.bytes()) {
        return false;
    }
    upper.clear();
    upper.text(-2, -1, "abc");
    upper.text(127, 63, "XYZ");
    return true;
}

bool curves_menu_persistence() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    Test::reset();
    Store store{};
    if (!boot(store)) {
        return false;
    }
    store.data().model.inputs[0].curve = 4;
    store.data().model.mixes[0].curve = 2;
    if (!store.save() || !settle(store)) {
        return false;
    }
    fw::Diagnostics diagnostics{};
    diagnostics.use_model(store.data().model);
    fw::Menu menu{};
    menu.open();
    const auto press = [&](const Key key) {
        (void)menu.handle(key, store, diagnostics, RadioOutput::off);
    };
    press(Key::down);
    press(Key::ok);
    for (std::size_t i{0}; i < fw::menu_detail::curves_row; ++i) {
        press(Key::down);
    }
    press(Key::ok);
    if (menu.screen() != fw::MenuScreen::curves) {
        return false;
    }
    for (int i{0}; i < 3; ++i) {
        press(Key::down);
    }
    press(Key::ok);
    if (menu.screen() != fw::MenuScreen::editor) {
        return false;
    }
    press(Key::down);
    press(Key::down);
    press(Key::ok);
    for (int i{0}; i < 5; ++i) {
        press(Key::up);
    }
    press(Key::ok);
    if (!settle(store) || (store.data().model.curves[3].y[2] != 5)) {
        return false;
    }
    press(Key::ok_long);
    press(Key::ok);
    for (int i{0}; i < 100; ++i) {
        press(Key::up);
    }
    if (store.data().model.curves[3].x[1] != 49) {
        return false;
    }
    press(Key::cancel);
    if (menu.pending_model_edit() || (store.data().model.curves[3].x[1] != 0)) {
        return false;
    }
    press(Key::ok);
    for (int i{0}; i < 10; ++i) {
        press(Key::up);
    }
    press(Key::ok);
    if (!settle(store)) {
        return false;
    }
    press(Key::up);
    press(Key::up);
    press(Key::ok);
    if (menu.pending_model_edit()) {
        return false;
    }
    coretx::ui::Framebuffer display{};
    menu.render(store, diagnostics, RadioOutput::off, display);
    if ((display.character_width() != 6) || !display.pixel_at(125, 12)) {
        return false;
    }
    press(Key::cancel);
    if (menu.screen() != fw::MenuScreen::curves) {
        return false;
    }
    Store reboot{};
    return boot(reboot) && (reboot.data().model.curves[3].x[1] == 10) &&
           (reboot.data().model.curves[3].y[2] == 5) &&
           (reboot.data().model.inputs[0].curve == 4) && (reboot.data().model.mixes[0].curve == 2);
}

bool tank_menu_persistence() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    Test::reset();
    Store store{};
    if (!boot(store)) {
        return false;
    }
    fw::Diagnostics diagnostics{};
    diagnostics.use_model(store.data().model);
    fw::Menu menu{};
    menu.open();
    const auto press = [&](const Key key) {
        (void)menu.handle(key, store, diagnostics, RadioOutput::off);
    };
    press(Key::down);
    press(Key::ok);
    for (std::size_t i{0}; i < fw::menu_detail::tank_row; ++i) {
        press(Key::down);
    }
    press(Key::ok);
    if (menu.screen() != fw::MenuScreen::editor) {
        return false;
    }
    press(Key::ok);
    press(Key::up);
    press(Key::ok);
    if (store.data().model.tank.enabled || !menu.pending_model_edit()) {
        return false;
    }
    coretx::ui::Framebuffer conflict{}, expected{};
    menu.render(store, diagnostics, RadioOutput::off, conflict, false, true);
    expected.small_text(0, 58, coretx::ui::tr::tank_conflict);
    for (int y{58}; y < 64; ++y) {
        for (int x{0}; x < 128; ++x) {
            if (conflict.pixel_at(x, y) != expected.pixel_at(x, y)) {
                return false;
            }
        }
    }
    press(Key::cancel);
    press(Key::down);
    press(Key::down);
    press(Key::down);
    press(Key::ok);
    for (int i{0}; i < 10; ++i) {
        press(Key::up);
    }
    press(Key::ok);
    if (!settle(store)) {
        return false;
    }
    press(Key::down);
    press(Key::ok);
    for (int i{0}; i < 10; ++i) {
        press(Key::up);
    }
    press(Key::ok);
    if (!settle(store)) {
        return false;
    }
    for (int i{0}; i < 4; ++i) {
        press(Key::up);
    }
    press(Key::ok);
    press(Key::up);
    press(Key::ok);
    if (!settle(store) || !store.data().model.tank.enabled) {
        return false;
    }
    for (int i{0}; i < 5; ++i) {
        press(Key::down);
    }
    press(Key::ok);
    for (int i{0}; i < 25; ++i) {
        press(Key::down);
    }
    press(Key::ok);
    if (!settle(store) || (store.data().model.tank.steering_percent != 75)) {
        return false;
    }
    press(Key::down);
    press(Key::ok);
    press(Key::up);
    press(Key::up);
    press(Key::ok);
    if (!settle(store)) {
        return false;
    }
    press(Key::down);
    press(Key::ok);
    press(Key::down);
    press(Key::cancel);
    if (!store.data().model.tank.reverse_steering) {
        return false;
    }
    press(Key::ok);
    press(Key::down);
    press(Key::ok);
    if (!settle(store) || store.data().model.tank.reverse_steering) {
        return false;
    }
    press(Key::down);
    press(Key::down);
    press(Key::ok);
    for (int i{0}; i < 10; ++i) {
        press(Key::up);
    }
    press(Key::ok);
    if (!settle(store) || (store.data().model.tank.third_channel != 12)) {
        return false;
    }
    press(Key::up);
    press(Key::ok);
    press(Key::up);
    press(Key::ok);
    if (!settle(store) || !store.data().model.tank.third_motor) {
        return false;
    }
    const auto third_curve = store.data().model.tank.third_curve;
    press(Key::down);
    press(Key::down);
    press(Key::ok);
    press(Key::down);
    press(Key::down);
    press(Key::down);
    press(Key::ok);
    press(Key::up);
    press(Key::ok);
    if (!settle(store) || (store.data().model.curves[third_curve - 1].y[3] != 1)) {
        return false;
    }
    Store reboot{};
    if (!boot(reboot) || !reboot.data().model.tank.enabled ||
        reboot.data().model.tank.reverse_steering ||
        (reboot.data().model.tank.hysteresis_percent != 5) ||
        (reboot.data().model.tank.steering_percent != 75) ||
        !reboot.data().model.tank.third_motor || (reboot.data().model.tank.third_channel != 12) ||
        (reboot.data().model.tank.third_curve != third_curve) ||
        (reboot.data().model.curves[third_curve - 1].y[3] != 1)) {
        return false;
    }
    diagnostics.use_model(reboot.data().model);
    menu.open();
    const auto next = [&](const Key key) {
        (void)menu.handle(key, reboot, diagnostics, RadioOutput::off);
    };
    next(Key::down);
    next(Key::ok);
    for (std::size_t i{0}; i < fw::menu_detail::mixes_row; ++i) {
        next(Key::down);
    }
    next(Key::ok);
    std::size_t managed{};
    while ((managed < reboot.data().model.mixes.size()) &&
           (reboot.data().model.mixes[managed].role == coretx::MixRole::manual)) {
        next(Key::down);
        ++managed;
    }
    if (managed == reboot.data().model.mixes.size()) {
        return false;
    }
    next(Key::ok);
    next(Key::ok);
    if (menu.pending_model_edit()) {
        return false;
    }
    next(Key::cancel);
    next(Key::ok_long);
    next(Key::down);
    next(Key::ok);
    if (reboot.data().model.mixes.size() != store.data().model.mixes.size()) {
        return false;
    }
    coretx::ui::Framebuffer display{};
    menu.render(reboot, diagnostics, RadioOutput::off, display);
    next(Key::cancel);
    next(Key::cancel);
    for (std::size_t i{fw::menu_detail::mixes_row}; i < fw::menu_detail::tank_row; ++i) {
        next(Key::down);
    }
    next(Key::ok);
    next(Key::ok);
    next(Key::down);
    next(Key::ok);
    if (!settle(reboot) || reboot.data().model.tank.enabled) {
        return false;
    }
    for (const auto& line : reboot.data().model.mixes) {
        if (line.role != coretx::MixRole::manual) {
            return false;
        }
    }
    Store disabled{};
    return boot(disabled) && !disabled.data().model.tank.enabled &&
           (disabled.data().model.tank.steering_percent == 75) &&
           (disabled.data().model.tank.left_channel == 10) &&
           (disabled.data().model.tank.third_curve == third_curve) &&
           (disabled.data().model.curves[third_curve - 1].y[3] == 1);
}

bool tank_module_disabled() {
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    namespace codec = coretx::storage::detail;
    Test::reset();
    Store store{};
    if (!boot(store)) {
        return false;
    }
    fw::Diagnostics diagnostics{};
    diagnostics.use_model(store.data().model);
    fw::Menu menu{};
    menu.open();
    const auto press = [&](const Key key) {
        (void)menu.handle(key, store, diagnostics, RadioOutput::off);
    };
    press(Key::down);
    press(Key::ok);
    for (std::size_t i{0}; i < fw::menu_detail::curves_row; ++i) {
        press(Key::down);
    }
    press(Key::ok);
    if (menu.screen() != fw::MenuScreen::curves) {
        return false;
    }
    md::Data data{};
    data.radio = legacy_radio;
    data.model.tank.steering_percent = 73;
    data.model.tank.reverse_steering = false;
    md::Record record{};
    md::Data restored{};
    md::Info info{};
    if (!legacy_curve_record(data, 9, record) ||
        (md::decode<true>(record, 7, tx, restored, info) != 1) ||
        (restored.model.tank != data.model.tank)) {
        return false;
    }
    codec::Reader cursor{std::span{record}.first(md::record_size - 4), 34};
    if (!codec::transfer_model_counts(cursor, restored.model) ||
        !codec::transfer_model_lines(cursor, restored.model, true, false, 9) ||
        !codec::transfer_model_extension(cursor, restored.model, 9) ||
        !codec::transfer_multiswitch(cursor, restored.model, true) ||
        !codec::transfer_dashboard_options(cursor, restored.model, true) ||
        !codec::transfer_multiswitch_controls(cursor, restored.model) ||
        !md::transfer_curves(cursor, restored.model, true)) {
        return false;
    }
    record[cursor.position] |= 1;
    codec::Writer crc{std::span{record}.last(4)};
    crc.word(coretx::storage::crc32(std::span{record}.first(md::record_size - 4)));
    if (md::decode<true>(record, 7, tx, restored, info) != 4) {
        return false;
    }
    std::copy(record.begin(), record.end(),
              Test::context.bytes.begin() + md::base + 7 * 2 * md::record_size);
    const auto before = Test::context.bytes;
    Store reboot{};
    return !boot(reboot) && !reboot.editable() && !reboot.save() && (Test::context.bytes == before);
}
bool elrs_arming_menu() {
    if constexpr (!fw::features::crsf) return true;
    struct Scenario {};
    using Test = coretx::test::FakeApplication<Scenario, Context, Memory>;
    using Store = fw::ModelStorage<Test::Board>;
    Test::reset();
    Store store{};
    if (!boot(store)) return false;
    fw::Diagnostics diagnostics{};
    diagnostics.use_model(store.data().model);
    fw::Menu menu{};
    menu.open();
    const auto press = [&](const Key key, const RadioOutput output = RadioOutput::off) {
        return menu.handle(key, store, diagnostics, output);
    };
    (void)press(Key::down);
    (void)press(Key::ok);
    for (std::size_t i{}; i < fw::menu_detail::rf_row; ++i) (void)press(Key::down);
    (void)press(Key::ok);
    const auto row = fw::menu_detail::arming_mode_row(
        fw::menu_detail::bind_available(store.data().radio.output));
    for (std::size_t i{}; i < row; ++i) (void)press(Key::down);
    (void)press(Key::ok, RadioOutput::external);
    if (menu.editing() || store.data().model.elrs_arming.switch_mode) return false;
    (void)press(Key::ok);
    (void)press(Key::up);
    (void)press(Key::cancel);
    if (store.data().model.elrs_arming.switch_mode) return false;
    (void)press(Key::ok);
    (void)press(Key::up);
    (void)press(Key::ok);
    if (!settle(store) || !store.data().model.elrs_arming.switch_mode ||
        store.data().model.elrs_arming.condition.enabled()) return false;
    (void)press(Key::down);
    (void)press(Key::ok);
    (void)press(Key::up);
    (void)press(Key::ok);
    if (!settle(store) || !store.data().model.elrs_arming.condition.enabled()) return false;
    auto choice = fw::menu_detail::condition_choice(store.data().model.elrs_arming.condition);
    const auto dashboard = fw::menu_detail::condition_choice(
        {true, coretx::dashboard_switch_index, coretx::SwitchPosition::down});
    (void)press(Key::ok);
    for (int i = 0; choice != dashboard && i < 1000; ++i) {
        const auto next = fw::menu_detail::change_condition(choice, 1, diagnostics, true);
        if (next == choice) return false;
        (void)press(Key::up);
        choice = next;
    }
    if (choice != dashboard) return false;
    (void)press(Key::ok);
    if (!settle(store) || store.data().model.elrs_arming.condition.index() !=
                              coretx::dashboard_switch_index) return false;
    (void)press(Key::ok);
    for (int i = 0; choice != -dashboard && i < 1000; ++i) {
        const auto next = fw::menu_detail::change_condition(choice, -1, diagnostics, true);
        if (next == choice) return false;
        (void)press(Key::down);
        choice = next;
    }
    if (choice != -dashboard) return false;
    (void)press(Key::ok);
    if (!settle(store) || !store.data().model.elrs_arming.condition.inverted()) return false;
    Store reboot{};
    return boot(reboot) && reboot.data().model.elrs_arming.switch_mode &&
           fw::menu_detail::condition_choice(reboot.data().model.elrs_arming.condition) == choice;
}
} // namespace

int main() {
    int failed{};
    const auto check = [&](const bool ok, const char* name) {
        if (!ok) {
            std::fprintf(stderr, "FAILED: %s\n", name);
            ++failed;
        }
    };
    check(codec(), "bounded model codec, CRC, identity and version");
    check(model_transfer(), "model transfer validates records and preserves local radio settings");
    check(usb_protocol_parser(), "bounded CRC-checked USB frame parsing");
    check(usb_upload(), "USB upload rejects incomplete, duplicated and corrupt chunks");
    if constexpr (fw::features::tankmix) {
        check(tank_codec(), "maximum-size firmware tank settings and module ownership roundtrip");
    }
    check(active_first_loading(), "startup scan follows the configured model exposure policy");
    check(background_loading_errors(), "errors in inactive models block writes in either mode");
    check(obsolete_models_can_be_recreated(), "obsolete models rejected, explicit reset allowed");
    check(readable_old_formats_require_conversion(),
          "readable old formats require consent, preserve data on conversion and reboot normally");
    check(conversion_preflight_refuses_unreadable_models(),
          "unreadable models prevent offering startup conversion without writing");
    check(dashboard_feature_gates(), "dashboard pages and model menus follow feature options");
    check(trim_menu_persistence(), "trim modes, cancellation and values persist per model");
    check(rf_ui_interlocks(), "optional RF UI interlocks");
    check(elrs_arming_menu(), "ELRS arming menu, RF lock and persistence");
    check(multiswitch_menu_persistence(), "MultiSwitch edits, cancellation, reboot, copy/new");
    check(multiswitch_condition_choices(), "combined switch choices use available switch levels");
    check(dashboard_and_logical_menu_persistence(),
          "dashboard/LS edits, cancel, cycle, reboot, copy/new");
    check(logical_threshold_percentages(),
          "logical thresholds display and edit whole percentages, preserving legacy values");
    check(model_management(), "eight models, copy, names, per-model RF and reboot");
    check(interrupted_journals(), "power loss during model and directory writes");
    check(failures_and_wrap(), "verify failure, generation wrap and newer version protection");
    check(queued_save_and_directory_version(), "queued receiver save and future directory layout");
    check(initialize_foreign_memory(),
          "explicit initialization preserves global settings, clearing models and receiver IDs");
    check(interrupted_model_reset(),
          "interrupted model resets remain blocked and can be restarted");
    check(pending_migration_blocks_models(), "pending or torn migration markers block startup");
    check(fixed_sticks(), "physical sticks preserve calibration and polarity");
    check(menu_scrolling(), "6x10 model actions scroll the fifth row into view");
    check(editor_navigation(), "compact menu, live editor, cancellation and RF-off gate");
    check(editor_activity_markers(),
          "input/mixer execution markers remain distinct from selection");
    check(curves_menu_persistence(), "curve point editor, X/Y selection, cancellation and reboot");
    if constexpr (fw::features::tankmix) {
        check(tank_menu_persistence(), "tank setup, owned read-only mixers, disable and reboot");
    } else {
        check(tank_module_disabled(), "tank-free menu and unsupported-model write protection");
    }
    return failed != 0;
}
