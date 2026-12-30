// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/model_converter.hpp"
#include "coretx/ui/ui.hpp"

#include <cstdio>
#include <cstdlib>

namespace {
namespace md = coretx::firmware::models;
namespace store = coretx::storage;
constexpr coretx::afhds2a::TxId tx{0x12345678};
static_assert(store::format_version ==
    (coretx::firmware::features::minimal_sender_ui ? 21
     : coretx::firmware::features::x9e ? 28 : coretx::firmware::features::t12 ? 27
     : coretx::firmware::features::pocket ? 24 : coretx::firmware::features::i6_switch_labels ? 23 : 22));

void check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "ELRS arming storage FAIL %d\n", line);
        std::exit(1);
    }
}
#define CHECK(...) check(static_cast<bool>((__VA_ARGS__)), __LINE__)

void i6_telemetry_favorites() {
    if constexpr (coretx::firmware::features::minimal_sender_ui) {
        namespace tm = coretx::telemetry;
        md::Data data{md::empty_model}, restored{md::empty_model};
        data.radio.transmitter = tx;
        data.model.elrs_arming = {true, {true, 3, coretx::SwitchPosition::down, true}};
        md::Record old{}, current{};
        md::Info info{};
        CHECK(md::encode_native<false, false, md::original_i6_arming_format>(
            data, 0, true, 1, old));
        CHECK(md::decode(old, 0, tx, restored, info) == 3);
        CHECK(md::decode<true>(old, 0, tx, restored, info) == 1);
        CHECK(restored.model.elrs_arming.switch_mode);
        auto& dashboard = restored.model.telemetry_dashboard;
        dashboard.enabled = true;
        dashboard.pins[0] = tm::sensor_id({tm::Source::afhds2a, tm::Quantity::temperature, 0, 1});
        dashboard.pins[1] = tm::sensor_id({tm::Source::afhds2a, tm::Quantity::temperature, 1, 1});
        const auto expected = dashboard;
        CHECK(md::encode(restored, 0, true, 2, current));
        CHECK(current[4] == md::original_i6_telemetry_format);
        CHECK(md::decode(current, 0, tx, data, info) == 1);
        CHECK(data.model.telemetry_dashboard == expected);
        CHECK(data.model.elrs_arming.switch_mode);
        CHECK(md::decode<true>(old, 0, tx, data, info) == 1);
        CHECK(data.model.telemetry_dashboard == tm::DashboardSettings{});
    } else if constexpr (md::receiver_output_layout) {
        namespace tm = coretx::telemetry;
        md::Data data{md::empty_model}, restored{md::empty_model};
        data.radio.transmitter = tx;
        data.model.elrs_arming = {true, {true, 3, coretx::SwitchPosition::down, true}};
        auto& dashboard = data.model.telemetry_dashboard;
        dashboard.enabled = true;
        for (std::uint8_t i{}; i < tm::legacy_dashboard_pin_capacity; ++i) {
            dashboard.pins[i] = tm::sensor_id(
                {tm::Source::afhds2a, tm::Quantity::temperature, i, 1});
        }
        md::Record record{};
        md::Info info{};
        CHECK(md::encode_native<true, false, md::original_i6_telemetry_format, true>(
            data, 0, true, 1, record));
        CHECK(md::decode<true, false, true>(record, 0, tx, restored, info) == 1);
        CHECK(restored.model.telemetry_dashboard == dashboard);
        CHECK(restored.model.elrs_arming.switch_mode);
        dashboard.pins[tm::legacy_dashboard_pin_capacity] = tm::sensor_id(
            {tm::Source::afhds2a, tm::Quantity::temperature, 4, 1});
        CHECK(!md::encode_native<true, false, md::original_i6_telemetry_format, true>(
            data, 0, true, 1, record));
    }
}

bool same(const coretx::ElrsArming& a, const coretx::ElrsArming& b) {
    return a.switch_mode == b.switch_mode &&
           a.condition.enabled() == b.condition.enabled() &&
           a.condition.index() == b.condition.index() &&
           a.condition.position() == b.condition.position() &&
           a.condition.inverted() == b.condition.inverted();
}

void roundtrips() {
    md::Data data{md::empty_model}, restored{md::empty_model};
    data.radio.transmitter = tx;
    md::Info info{};
    coretx::ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    store::State portable{};
    md::Record native{}, old{};
    store::Record snapshot{};
    // Include every physical position, both logical states and disabled-but-selected values.
    for (unsigned index = 0; index < coretx::multiswitch_switch_base; ++index) {
        if (index >= coretx::physical_switch_count && !coretx::logical_index(index)) continue;
        const bool logical = coretx::logical_index(index);
        if (logical) {
            data.model.logical_switches[index - coretx::switch_count].function =
                coretx::LogicalFunction::greater;
        }
        for (int position = -1; position < 8; ++position) {
            if (logical && position != -1 && position != 1) continue;
            for (unsigned flags = 0; flags < 8; ++flags) {
                data.model.elrs_arming = {
                    (flags & 1U) != 0,
                    {(flags & 2U) != 0, static_cast<std::uint8_t>(index),
                     static_cast<coretx::SwitchPosition>(position), (flags & 4U) != 0}};
                CHECK(coretx::validate(data.model));
                CHECK(md::encode(data, 0, true, 42, native));
                CHECK(md::decode(native, 0, tx, restored, info) == 1);
                CHECK(same(data.model.elrs_arming, restored.model.elrs_arming));
                CHECK(store::encode(data.model, setup, 42, snapshot));
                CHECK(store::decode(snapshot, portable));
                CHECK(same(data.model.elrs_arming, portable.model.elrs_arming));
            }
        }
    }
    // CH5 mode must retain the remembered switch specification, not silently discard it.
    data.model.elrs_arming = {false, {false, 3, coretx::SwitchPosition::down, true}};
    CHECK(!md::encode_native<false, false, md::pre_elrs_arming_format>(
        data, 0, true, 42, old));
    const store::detail::StateView<const coretx::Model, const coretx::ControlSetup> view{
        data.model, setup};
    store::detail::Writer rejected{snapshot};
    CHECK(!store::detail::transfer(rejected, view, true, true, true, true, true, true,
                                   store::pre_elrs_arming_format));
    // Reset stale arming settings on in-place historical migration.
    data.model.elrs_arming = {};
    CHECK(md::encode_native<false, false, md::pre_elrs_arming_format>(
        data, 0, true, 42, old));
    restored.model.elrs_arming = {true, {true, 3, coretx::SwitchPosition::down, true}};
    CHECK(md::decode(old, 0, tx, restored, info) == 3);
    CHECK(md::decode<true>(old, 0, tx, restored, info) == 1);
    CHECK(same(restored.model.elrs_arming, {}));
    CHECK(md::encode(restored, 0, true, 42, native));
    CHECK(native[4] == coretx::firmware::converter_target);
    for (unsigned version = md::pre_elrs_arming_format + 1U;
         version < md::elrs_arming_format; ++version) {
        old = native;
        old[4] = static_cast<std::uint8_t>(version);
        store::detail::Writer crc{std::span{old}.last(4)};
        crc.word(store::crc32(std::span{old}.first(old.size() - 4)));
        CHECK(md::decode<true>(old, 0, tx, restored, info) == 3);
    }
    if constexpr (!md::wide_layout) {
        data.model.elrs_arming = {true, {true, 3, coretx::SwitchPosition::down, true}};
        CHECK(md::encode_native<true, false, md::original_i6_arming_format, true>(
            data, 0, true, 42, old));
        CHECK(md::decode<false, false, true>(old, 0, tx, restored, info) == 1);
        CHECK(same(data.model.elrs_arming, restored.model.elrs_arming));
        if constexpr (coretx::firmware::features::minimal_sender_ui) {
            CHECK(md::decode(old, 0, tx, restored, info) == 3);
            CHECK(md::decode<true>(old, 0, tx, restored, info) == 1);
        } else {
            CHECK(md::decode(old, 0, tx, restored, info) == 3);
            CHECK(md::decode<true>(old, 0, tx, restored, info) == 3);
        }
    }
    data.model.elrs_arming = {};
    snapshot.fill(0xFF);
    store::detail::Writer payload{std::span{snapshot}.subspan(store::header_size)};
    CHECK(store::detail::transfer(payload, view, true, true, true, true, true, true,
                                 store::pre_elrs_arming_format));
    store::detail::Writer header{std::span{snapshot}.first(store::header_size)};
    header.word(store::detail::magic);
    header.field(store::pre_elrs_arming_format);
    header.field(static_cast<std::uint16_t>(payload.position));
    header.word(42);
    header.word(0);
    store::detail::Writer crc{std::span{snapshot}.subspan(12, 4)};
    crc.word(store::detail::record_crc(snapshot));
    portable.model.elrs_arming = {true, {true, 3, coretx::SwitchPosition::down, true}};
    CHECK(store::decode_parts(snapshot, portable.model, portable.setup));
    CHECK(same(portable.model.elrs_arming, {}));
    for (unsigned version = store::pre_elrs_arming_format + 1U;
         version < store::elrs_arming_format; ++version) {
        snapshot[4] = static_cast<std::uint8_t>(version);
        store::detail::Writer checksum{std::span{snapshot}.subspan(12, 4)};
        checksum.word(store::detail::record_crc(snapshot));
        CHECK(store::decode(snapshot, portable).status.code == store::Error::version);
    }
}

void invalid_conditions() {
    md::Data data{md::empty_model};
    data.radio.transmitter = tx;
    md::Record native{};
    store::Record portable{};
    coretx::ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    for (const auto condition : {
             coretx::Condition{true, 127},
             coretx::Condition{false, 255},
             coretx::Condition{true, 0, static_cast<coretx::SwitchPosition>(8)},
             coretx::Condition{false, 0, static_cast<coretx::SwitchPosition>(-2)},
             coretx::Condition{true, static_cast<std::uint8_t>(coretx::switch_count)},
             coretx::Condition{true, static_cast<std::uint8_t>(coretx::switch_count),
                               coretx::SwitchPosition::middle},
             coretx::Condition{true, static_cast<std::uint8_t>(coretx::physical_switch_count)},
             coretx::Condition{false, static_cast<std::uint8_t>(coretx::multiswitch_switch_base)}}) {
        for (const bool mode : {false, true}) {
            data.model.elrs_arming = {mode, condition};
            const auto status = coretx::validate(data.model);
            CHECK(!status && status.code == coretx::ErrorCode::condition &&
                  status.stage == coretx::Stage::model);
            CHECK(!md::encode(data, 0, true, 1, native));
            CHECK(!store::encode(data.model, setup, 1, portable));
        }
    }
    data.model.elrs_arming = {true, {}};
    CHECK(coretx::validate(data.model)); // Unselected switch mode is a UI warning, not invalid data.
    CHECK(md::encode(data, 0, true, 1, native));
    CHECK(store::encode(data.model, setup, 1, portable));
}

void wire_validation() {
    for (const auto bytes : {std::array<std::uint8_t, 2>{0x80, 0},
                             std::array<std::uint8_t, 2>{0x48, 0},
                             std::array<std::uint8_t, 2>{0x02, 255}}) {
        coretx::Model model{};
        store::detail::Reader in{bytes};
        const auto transferred = store::detail::transfer_elrs_arming(in, model);
        CHECK(!transferred || !coretx::validate(model));
    }
    constexpr std::array<std::uint8_t, 2> selected{0x17, 3}; // mode, enabled, inverted, down.
    coretx::Model model{};
    store::detail::Reader in{selected};
    CHECK(store::detail::transfer_elrs_arming(in, model));
    CHECK(same(model.elrs_arming, {true, {true, 3, coretx::SwitchPosition::down, true}}));
    std::array<std::uint8_t, 1> truncated{};
    store::detail::Reader short_in{truncated};
    CHECK(!store::detail::transfer_elrs_arming(short_in, model));
}

void dashboard_switch() {
    using namespace coretx;
    constexpr auto index = dashboard_switch_index;
    const Source source{SourceKind::switch_position, index, false};
    const Condition down{true, index, SwitchPosition::down};
    const Condition up{true, index, SwitchPosition::up};
    Controls controls{};
    CHECK(!controls.dashboard_active);
    CHECK(detail::source_value(source, controls, {}) == -resolution);
    CHECK(!detail::matches(down, controls, {}));
    CHECK(detail::matches(up, controls, {}));
    controls.dashboard_active = true;
    CHECK(detail::source_value(source, controls, {}) == resolution);
    CHECK(detail::source_value({SourceKind::switch_position, index, true}, controls, {}) == -resolution);
    CHECK(detail::matches(down, controls, {}));
    CHECK(!detail::matches(up, controls, {}));
    CHECK(!detail::matches({true, index, SwitchPosition::down, true}, controls, {}));
    CHECK(!detail::valid_condition({true, index, SwitchPosition::middle}));

    ui::detail::SwitchChoices choices{};
    choices.dashboard = true;
    const auto selected = ui::detail::condition_choice(down);
    CHECK(ui::detail::step_condition(0, -1, choices, condition_count + 1) == -selected);
    CHECK(ui::detail::step_condition(0, 1, choices, condition_count + 1) == selected);
    CHECK(ui::detail::select_condition(selected).index() == index);
    CHECK(ui::detail::select_condition(-selected).inverted());
    ui::detail::ConditionLabelBuffer label{};
    CHECK(ui::detail::condition_label(down, label, nullptr) == "DSH");
    CHECK(ui::detail::condition_label(up, label, nullptr) == "!DSH");
    const auto source_choice = ui::detail::source_choice(source, true);
    CHECK(ui::detail::select_source(source_choice, false).index == index);

    md::Data data{md::empty_model}, restored{md::empty_model};
    data.radio.transmitter = tx;
    data.model.inputs.resize<1>();
    data.model.mixes.resize<1>();
    data.model.inputs[0].source = source;
    data.model.inputs[0].condition = up;
    data.model.mixes[0].source = {SourceKind::switch_position, index, true};
    data.model.mixes[0].condition = {true, index, SwitchPosition::down, true};
    data.model.elrs_arming = {true, down};
    data.model.logical_switches[0].function = LogicalFunction::and_;
    data.model.logical_switches[0].a = index;
    data.model.logical_switches[0].position_a = SwitchPosition::down;
    data.model.logical_switches[0].b = index;
    data.model.logical_switches[0].position_b = SwitchPosition::down;
    CHECK(validate(data.model));
    LogicalState logical{};
    CHECK((detail::evaluate_logical(data.model, controls, logical).active & 1U) != 0);
    MultiSwitchControl control{};
    CHECK(!control.set_condition(down));
    md::Record native{};
    md::Info info{};
    CHECK(md::encode(data, 0, true, 1, native));
    CHECK(md::decode(native, 0, tx, restored, info) == 1);
    const auto same_model = [&](const Model& model) {
        return model.inputs[0].source.index == index &&
               model.inputs[0].condition.index() == index &&
               model.inputs[0].condition.position() == SwitchPosition::up &&
               model.mixes[0].source.index == index && model.mixes[0].source.inverted &&
               model.mixes[0].condition.index() == index && model.mixes[0].condition.inverted() &&
               model.logical_switches[0].a == index && model.logical_switches[0].b == index &&
               same(model.elrs_arming, data.model.elrs_arming);
    };
    CHECK(same_model(restored.model));
    ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    store::Record snapshot{};
    store::State portable{};
    CHECK(store::encode(data.model, setup, 1, snapshot));
    CHECK(store::decode(snapshot, portable));
    CHECK(same_model(portable.model));
    if constexpr (!md::wide_layout) {
        CHECK(!md::encode_native<true, false, md::original_i6_receiver_output_format, true>(
            data, 0, true, 1, native));
        CHECK(md::encode_native<true, false, md::original_i6_arming_format, true>(
            data, 0, true, 1, native));
        CHECK(md::decode<false, false, true>(native, 0, tx, restored, info) == 1);
        CHECK(same_model(restored.model));
    }
}

void dashboard_legacy_rejection() {
    using namespace coretx;
    md::Data data{md::empty_model}, restored{md::empty_model};
    data.radio.transmitter = tx;
    data.model.inputs.resize<1>();
    md::Record native{};
    md::Info info{};
    data.model.inputs[0].source = {SourceKind::switch_position, dashboard_switch_index};
    CHECK(!md::encode_native<false, false, md::pre_elrs_arming_format>(
        data, 0, true, 1, native));
    ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    store::Record snapshot{};
    const store::detail::StateView<const Model, const ControlSetup> view{data.model, setup};
    store::detail::Writer rejected{snapshot};
    CHECK(!store::detail::transfer(rejected, view, true, true, true, true, true, true,
                                   store::pre_elrs_arming_format));
    const store::State const_state{data.model, setup};
    store::detail::Writer rejected_state{snapshot};
    CHECK(!store::detail::transfer(rejected_state, const_state, true, true, true, true, true, true,
                                   store::pre_elrs_arming_format));
    data.model.inputs[0].source = {};
    data.model.inputs[0].condition = {true, dashboard_switch_index, SwitchPosition::down};
    CHECK(!md::encode_native<false, false, md::pre_elrs_arming_format>(
        data, 0, true, 1, native));
    data.model.inputs[0].condition = {};
    data.model.logical_switches[0].function = LogicalFunction::and_;
    data.model.logical_switches[0].a = dashboard_switch_index;
    CHECK(!md::encode_native<false, false, md::pre_elrs_arming_format>(
        data, 0, true, 1, native));
    data.model.logical_switches[0] = {};
    CHECK(md::encode_native<false, false, md::pre_elrs_arming_format>(
        data, 0, true, 1, native));
    const auto set_field = [](auto& record, const std::size_t offset, const unsigned shift,
                              const unsigned width, const unsigned value) {
        for (unsigned bit = 0; bit < width; ++bit) {
            const auto pos = shift + bit;
            auto& byte = record[offset + pos / 8];
            const auto mask = static_cast<std::uint8_t>(1U << (pos % 8));
            byte = static_cast<std::uint8_t>((byte & ~mask) |
                                            (((value >> bit) & 1U) ? mask : 0));
        }
    };
    const bool expanded = store::detail::expanded_model(md::pre_elrs_arming_format);
    const unsigned source_bits = expanded ? 8U : 7U;
    const unsigned source_code = expanded ? 97U + dashboard_switch_index : 127U;
    const auto native_offset = 24U + md::Name{}.size();
    for (bool condition : {false, true}) {
        auto corrupt = native;
        if (condition) {
            set_field(corrupt, native_offset, 3U + source_bits + 2U, 9, 511);
        } else {
            set_field(corrupt, native_offset, 3, source_bits, source_code);
        }
        store::detail::Writer checksum{std::span{corrupt}.last(4)};
        checksum.word(store::crc32(std::span{corrupt}.first(corrupt.size() - 4)));
        CHECK(md::decode<true>(corrupt, 0, tx, restored, info) != 1);
    }

    snapshot.fill(0xFF);
    store::detail::Writer payload{std::span{snapshot}.subspan(store::header_size)};
    CHECK(store::detail::transfer(payload, view, true, true, true, true, true, true,
                                  store::pre_elrs_arming_format));
    store::detail::Writer header{std::span{snapshot}.first(store::header_size)};
    header.word(store::detail::magic);
    header.field(store::pre_elrs_arming_format);
    header.field(static_cast<std::uint16_t>(payload.position));
    header.word(1);
    header.word(0);
    const auto portable_offset = store::header_size + 2 + calibration_count * 8;
    for (bool condition : {false, true}) {
        auto corrupt = snapshot;
        if (condition) {
            set_field(corrupt, portable_offset, 3U + source_bits + 2U, 9, 511);
        } else {
            set_field(corrupt, portable_offset, 3, source_bits, source_code);
        }
        store::detail::Writer checksum{std::span{corrupt}.subspan(12, 4)};
        checksum.word(store::detail::record_crc(corrupt));
        store::State decoded{};
        CHECK(!store::decode(corrupt, decoded));
    }
}

template <typename Data = md::Data, typename Snapshot = store::State>
void labels() {
    if constexpr (coretx::firmware::features::switch_labels) {
        // The arming extension must precede the optional sparse label tail.
        Data data{md::empty_model}, restored{md::empty_model};
        data.radio.transmitter = tx;
        auto& labels = data.model.switch_label_settings();
        labels.enabled = true;
        labels.text[0] = {'A', 'R', 'M'};
        labels.position_text[2] = {'O', 'N'};
        data.model.elrs_arming = {true, {true, 3, coretx::SwitchPosition::down, true}};
        md::Record native{};
        md::Info info{};
        CHECK(md::encode(data, 0, true, 1, native));
        CHECK(md::decode(native, 0, tx, restored, info) == 1);
        const auto& actual = restored.model.switch_label_settings();
        CHECK(actual.enabled == labels.enabled && actual.text == labels.text &&
              actual.position_text == labels.position_text);
        CHECK(same(data.model.elrs_arming, restored.model.elrs_arming));
        store::Record snapshot{};
        Snapshot portable{};
        coretx::ControlSetup setup{};
        setup.calibration.fill({0, 2048, 4095});
        CHECK(store::encode(data.model, setup, 1, snapshot));
        CHECK(store::decode(snapshot, portable));
        const auto& saved = portable.model.switch_label_settings();
        CHECK(saved.enabled == labels.enabled && saved.text == labels.text &&
              saved.position_text == labels.position_text);
        CHECK(same(data.model.elrs_arming, portable.model.elrs_arming));
        data.model.elrs_arming = {};
        CHECK(md::encode_native<false, false, md::pre_elrs_arming_format>(
            data, 0, true, 1, native));
        CHECK(md::decode<true>(native, 0, tx, restored, info) == 1);
        CHECK(actual.enabled == labels.enabled && actual.text == labels.text &&
              actual.position_text == labels.position_text);
        CHECK(same(restored.model.elrs_arming, {}));
    }
}
} // namespace

int main() {
    i6_telemetry_favorites();
    roundtrips();
    invalid_conditions();
    wire_validation();
    dashboard_switch();
    dashboard_legacy_rejection();
    labels();
    std::printf("ELRS arming storage passed: native=%u portable=%u Model=%zu ElrsArming=%zu\n",
                md::format_version, store::format_version, sizeof(coretx::Model),
                sizeof(coretx::ElrsArming));
}
