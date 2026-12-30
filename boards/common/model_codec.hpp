// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/controls.hpp"
#include "boards/common/model_format.hpp"
#include "boards/common/radio_settings.hpp"
#include "boards/common/crsf_link.hpp"

#include <memory>

namespace coretx::firmware::models {
static_assert((directory_base + 128) <= memory_size);
// Curve references reuse line padding; packed labels and tank metadata retain the journal size.
static_assert((34 + 2 + (max_input_lines * coretx::storage::detail::packed_model::input_bytes) +
               (features::x9e ? (max_input_lines * 3 + 7) / 8 : 0) +
               (max_mix_lines * coretx::storage::detail::packed_model::mix_bytes) +
               (channel_count * coretx::storage::detail::packed_model::output_bytes) +
               coretx::storage::detail::packed_model::dashboard_bytes +
               (features::x9e || native_telemetry_layout
                    ? (logical_switch_count * 41U) / 8U : logical_switch_count * 7) +
               (multiswitch_page_count * 45) + 1 +
               (multiswitch_page_count * multiswitch_function_count *
                22U) / 8U +
               trim_count + 1 + curve_count * 8 + (max_mix_lines + 7) / 8 + 5 + features::x9e +
               (max_mix_lines + 3) / 4 + (features::x9e ? 4 : 0) +
               (native_telemetry_layout ? 3 * telemetry::dashboard_pin_capacity : 0) +
               features::x9e + 2) <=
              (record_size - 4));
using Record = std::array<std::uint8_t, record_size>;
using Name = std::array<char, 12>;
inline constexpr std::uint32_t review_required = unchecked_hardware_revision;
static_assert(crsf_baudrates.size() <= 8);
static_assert(max_input_lines < 128);

struct EmptyModel {};
inline constexpr EmptyModel empty_model{};

struct Data {
    constexpr Data() noexcept = default;
    // Avoids copying the flash-resident diagnostic_model; the owner fills the model at runtime.
    constexpr explicit Data(EmptyModel) noexcept : model{} {}

    Model model{diagnostic_model};
    RadioSettings radio{};
    Name name{'M', 'o', 'd', 'e', 'l', ' ', '0', '1'};
    // Retained in native records for compatibility and one-time sender settings migration.
    std::uint8_t baud_index{static_cast<std::uint8_t>(crsf_default_baudrate_index)};
    std::uint32_t hardware_revision{};
};

struct Info {
    Name name{};
    std::uint32_t generation{};
    std::uint32_t checksum{};
    std::uint8_t bank{};
    bool present{};
    bool valid{};
};

constexpr void default_name(Name& name, const std::size_t index) noexcept {
    name = {'M', 'o', 'd', 'e', 'l', ' ', '0', static_cast<char>('1' + index)};
}

constexpr void four_channel_model(Model& model) noexcept {
    // Reconstruct in caller-owned storage instead of assigning a full-model stack temporary.
    std::destroy_at(&model);
    std::construct_at(&model);
    model.inputs.resize<4>();
    model.mixes.resize<4>();
    constexpr std::array<std::uint8_t, 4> stick_sources{3, 2, 1, 0}; // LH, LV, RV, RH
    for (std::size_t i{0}; i < 4; ++i) {
        model.inputs[i].destination = static_cast<std::uint8_t>(i);
        model.inputs[i].source.index = features::x9e ? stick_sources[i] : static_cast<std::uint8_t>(i);
        model.inputs[i].trim = TrimSource::automatic;
        model.mixes[i].destination = static_cast<std::uint8_t>(i);
        model.mixes[i].source = {SourceKind::input, static_cast<std::uint8_t>(i), false};
        model.mixes[i].carry_trim = true;
    }
}
constexpr Model four_channel_model() noexcept {
    Model model{};
    four_channel_model(model);
    return model;
}

constexpr bool valid_data(const Data& data, const afhds2a::TxId transmitter) noexcept {
    if (!coretx::validate(data.model) || (data.radio.transmitter != transmitter) ||
        !afhds2a::valid_id(transmitter.value) || (data.radio.output > RadioOutput::external) ||
        (data.radio.channel_mode > afhds2a::ChannelMode::extended16) ||
        (data.radio.receiver_output > (receiver_output_layout ? afhds2a::ReceiverOutput::sbus
                                                             : afhds2a::ReceiverOutput::ibus)) ||
        (data.baud_index >= crsf_baudrates.size()) || (data.hardware_revision > review_required) ||
        (features::crsf_cells &&
         !valid_rx_voltage(data.model.rx_voltage_source, data.model.rx_voltage_instance)) ||
        ((data.radio.receiver.value != 0) && !afhds2a::valid_id(data.radio.receiver.value)) ||
        (data.name[0] == 0) || (data.name.back() != 0)) {
        return false;
    }
    for (const auto selection : data.model.auxiliary_rx_voltage()) {
        if (!valid_rx_voltage(selection.source, selection.instance)) {
            return false;
        }
    }
    bool ended{};
    for (const char ch : data.name) {
        if (ch == 0) {
            ended = true;
        } else if (ended || (ch < ' ') || (ch > '~')) {
            return false;
        }
    }
    return true;
}

template <typename Archive, typename Snapshot>
constexpr bool transfer_curves(Archive& archive, Snapshot& model, const bool enabled) noexcept {
    if (!coretx::storage::detail::transfer_curves(archive, model, enabled, false)) {
        return false;
    }
    if (!enabled) {
        return archive.good;
    }
    // The low two mixer selection bits are stored in the packed line's spare bits.
    for (std::size_t group{0}; group < model.mixes.size(); group += 8) {
        std::uint8_t high{};
        if constexpr (std::is_const_v<Snapshot>) {
            for (std::size_t i{group}; (i < group + 8) && (i < model.mixes.size()); ++i) {
                high |= static_cast<std::uint8_t>((model.mixes[i].curve >> 2) << (i - group));
            }
        }
        archive.field(high);
        if constexpr (!std::is_const_v<Snapshot>) {
            const auto remaining = std::min(std::size_t{8}, model.mixes.size() - group);
            if ((static_cast<unsigned>(high) >> remaining) != 0) {
                archive.reject(archive.position - 1);
            }
            for (std::size_t i{0}; i < remaining; ++i) {
                model.mixes[group + i].curve |=
                    static_cast<std::uint8_t>(((static_cast<unsigned>(high) >> i) & 1U) << 2);
            }
        }
    }
    return archive.good;
}

// A sparse list shares the existing journal's variable space with switch labels.
template <typename Archive, typename ModelType>
constexpr bool transfer_output_names(Archive& archive, ModelType& model) noexcept {
    if constexpr (std::is_const_v<ModelType>) {
        for (std::size_t i{}; i < model.output_names.size(); ++i) {
            const auto text = output_name_text(model.output_names[i]);
            if (text.empty()) continue;
            archive.field(static_cast<std::uint8_t>(i | (text.size() << 5)));
            for (const auto ch : text) {
                if (!output_name_characters.contains(ch)) return false;
                archive.field(static_cast<std::uint8_t>(ch));
            }
        }
        archive.field(std::uint8_t{0});
    } else {
        std::size_t minimum{};
        for (auto header = archive.byte(); archive.good && header; header = archive.byte()) {
            const auto index = static_cast<std::size_t>(header & 31U);
            const auto length = static_cast<std::size_t>(header >> 5);
            if (index < minimum || index >= model.output_names.size() ||
                length == 0 || length > output_name_length) return false;
            OutputName name{};
            for (auto& ch : std::span{name}.first(length)) {
                ch = static_cast<char>(archive.byte());
                if (!output_name_characters.contains(ch)) return false;
            }
            if (output_name_text(name).size() != length) return false;
            model.set_output_name(index, name);
            minimum = index + 1;
        }
    }
    return archive.good;
}

template <bool Previous = false, bool WithoutSwitchLabels = false,
          std::uint8_t Version = Previous ? previous_format_version
              : WithoutSwitchLabels ? receiver_output_format : format_version,
          bool OriginalI6 = false>
constexpr bool encode_native(const Data& data, const std::size_t index, const bool present,
                             const std::uint32_t generation, Record& record) noexcept {
    static_assert(!WithoutSwitchLabels || (features::i6_switch_labels && !Previous));
    constexpr auto version = Version;
    constexpr bool telemetry_layout = !OriginalI6 && !Previous && native_telemetry_layout;
    constexpr bool i6_telemetry_layout = (OriginalI6 || features::minimal_sender_ui) &&
                                          version >= original_i6_telemetry_format;
    constexpr auto arming_format = OriginalI6 ? original_i6_arming_format : elrs_arming_format;
    constexpr bool packed_controls_layout = telemetry_layout || version >= arming_format;
    constexpr bool store_receiver_output = receiver_output_layout &&
        (OriginalI6 ? version >= original_i6_receiver_output_format
                    : Previous ? version == original_i6_receiver_output_format
                               : version >= receiver_output_format);
    if constexpr (OriginalI6) {
        if constexpr (wide_layout) return false;
        if (data.model.has_switch_label_settings() || coretx::has_output_names(data.model) ||
            data.model.output_dashboard_enabled()) return false;
        if (i6_telemetry_layout &&
            std::ranges::any_of(std::span{data.model.telemetry_dashboard.pins}.subspan(
                                    telemetry::legacy_dashboard_pin_capacity),
                                [](const auto pin) { return pin != 0; })) return false;
        if (version != original_i6_legacy_format && version != original_i6_receiver_output_format &&
            version != original_i6_arming_format && version != original_i6_telemetry_format)
            return false;
    }
    if (version < arming_format &&
        uses_dashboard_switch(data.model)) return false;
    bool sbus = data.radio.receiver_output == afhds2a::ReceiverOutput::sbus;
    if ((index >= count) || !valid_data(data, data.radio.transmitter)) {
        return false;
    }
    if constexpr (Previous || WithoutSwitchLabels) {
        if (data.model.has_switch_label_settings()) return false;
    }
    if (data.model.has_switch_label_settings() &&
        switch_labels_format(version) <= pre_switch_labels_format) return false;
    if (!store_receiver_output && sbus) {
        return false;
    }
    if ((OriginalI6 || features::minimal_sender_ui || version < elrs_bind_format) &&
        data.model.elrs_bind_dashboard) return false;
    if constexpr (features::x9e && version <= elrs_bind_format) {
        if (data.model.top_rssi_source() != 0) return false;
    }
    if constexpr (Previous) {
        if ((!i6_telemetry_layout &&
             data.model.telemetry_dashboard != telemetry::DashboardSettings{}) ||
            std::ranges::any_of(data.model.crsf_channel_blocks(), std::identity{})) {
            return false;
        }
    }
    record.fill(0xFF);
    coretx::storage::detail::Writer out{record};
    out.word(magic);
    out.field(version);
    out.field(static_cast<std::uint8_t>(index));
    // Review revisions use the spare bits of four bounded header fields.
    const auto revision = data.hardware_revision;
    out.field(static_cast<std::uint8_t>(((revision & 0x7FU) << 1) | (present ? 1U : 0U)));
    out.field(static_cast<std::uint8_t>(((revision >> 7 & 0x1FU) << 3) | data.baud_index));
    out.word(generation);
    out.word(data.radio.transmitter.value);
    out.word(data.radio.receiver.value);
    out.field(static_cast<std::uint8_t>(((revision >> 12 & 0x3FU) << 2) |
                                        static_cast<unsigned>(data.radio.output)));
    out.field(static_cast<std::uint8_t>(((revision >> 18 & 0x7FU) << 1) |
                                        static_cast<unsigned>(data.radio.channel_mode)));
    // The final byte of the fixed name field was always a NUL.
    for (const auto ch : std::span{data.name}.first<Name{}.size() - 1>()) {
        out.field(static_cast<std::uint8_t>(ch));
    }
    bool has_output_names = coretx::has_output_names(data.model);
    if (features::output_names && (has_output_names || data.model.output_dashboard_enabled()) &&
        version < output_names_format) return false;
    out.field(data.model.rx_voltage_instance);
    // The receiver output uses the high bit of the bounded input count in native FlySky records.
    if (!coretx::storage::detail::transfer_model_counts(out, data.model, store_receiver_output ? &sbus : nullptr) ||
        !coretx::storage::detail::transfer_model_lines<true>(out, data.model, true, true,
                                                             version, telemetry_layout) ||
        !coretx::storage::detail::transfer_model_extension<true>(
            out, data.model, version, telemetry_layout) ||
        !coretx::storage::detail::transfer_multiswitch(out, data.model, true, true) ||
        !coretx::storage::detail::transfer_dashboard_options(
            out, data.model, true, true, telemetry_layout || i6_telemetry_layout,
            features::output_names && version >= output_names_format ? &has_output_names : nullptr,
            !OriginalI6 && !features::minimal_sender_ui && version >= elrs_bind_format) ||
        !(packed_controls_layout
              ? coretx::storage::detail::transfer_native_multiswitch_controls(out, data.model)
              : coretx::storage::detail::transfer_multiswitch_controls(out, data.model)) ||
        !models::transfer_curves(out, data.model, true) ||
        !coretx::storage::detail::transfer_tank(out, data.model)) {
        return false;
    }
    for (const auto selection : data.model.auxiliary_rx_voltage()) {
        out.field(static_cast<std::uint8_t>(selection.source));
        out.field(selection.instance);
    }
    if constexpr (telemetry_layout) {
        if (!coretx::storage::detail::transfer_telemetry_dashboard(
                out, data.model.telemetry_dashboard, true, false)) {
            return false;
        }
        if constexpr (features::x9e && !Previous) {
            if (!coretx::storage::detail::transfer_crsf_channel_blocks(
                    out, data.model, true, version > elrs_bind_format)) {
                return false;
            }
        }
        if (has_output_names && !transfer_output_names(out, data.model)) return false;
    }
    if (!coretx::storage::detail::transfer_elrs_arming(
            out, data.model, version >= arming_format)) return false;
    if constexpr (i6_telemetry_layout) {
        if (!coretx::storage::detail::transfer_telemetry_dashboard(
                out, data.model.telemetry_dashboard, true, false, true)) return false;
    }
    if constexpr (telemetry_layout && !WithoutSwitchLabels) {
        const auto label_format = switch_labels_format(version);
        if (!coretx::storage::detail::transfer_switch_labels(
                out, data.model, label_format > pre_switch_labels_format,
                label_format > pre_switch_labels_format + 1)) return false;
    }
    coretx::storage::detail::Writer crc{std::span{record}.last(4)};
    crc.word(coretx::storage::crc32(std::span{record}.first(record_size - 4)));
    return out.good && (out.position <= (record_size - 4));
}

constexpr bool encode(const Data& data, const std::size_t index, const bool present,
                      const std::uint32_t generation, Record& record) noexcept {
    return encode_native(data, index, present, generation, record);
}

// 0: erased, 1: valid, 2: damaged, 3: incompatible version, 4: unavailable module.
template <bool Historical = false, bool LegacyT12 = false, bool OriginalI6 = false>
constexpr int decode(const std::conditional_t<LegacyT12, std::array<std::uint8_t, legacy_record_size>,
                                               Record>& record,
                     const std::size_t index, const afhds2a::TxId transmitter,
                     Data& data, Info& info) noexcept {
    if (std::all_of(record.begin(), record.end(), [](auto b) { return b == 0xFF; })) {
        return 0;
    }
    if ((record[0] == 0) && (((record[1] == 'D') && (record[2] == 'L') && (record[3] == '1')) ||
                             ((record[1] == 0xFF) && (record[2] == 0xFF) && (record[3] == 0xFF)))) {
        return 0; // Uncommitted journal bank.
    }
    coretx::storage::detail::Reader crc{std::span{record}.last(4)};
    std::uint32_t checksum{};
    crc.word(checksum);
    if (checksum != coretx::storage::crc32(std::span{record}.first(record.size() - 4))) {
        return 2;
    }
    coretx::storage::detail::Reader in{std::span{record}.first(record.size() - 4)};
    std::uint32_t identifier{};
    std::uint8_t version{}, slot{};
    in.word(identifier);
    in.field(version);
    in.field(slot);
    if (identifier != magic) {
        return 2;
    }
    if constexpr (OriginalI6) {
        if (version != original_i6_legacy_format && version != original_i6_receiver_output_format &&
            version != original_i6_arming_format && version != original_i6_telemetry_format) {
            return 3;
        }
    } else if constexpr (LegacyT12) {
        static_assert(features::t12 || !LegacyT12);
        if (version != 15) {
            return 3;
        }
    } else if constexpr (Historical) {
        const bool sibling_flysky_format = receiver_output_layout && !features::minimal_sender_ui &&
            version == flysky_labeled_elrs_arming_format;
        if (((version > format_version) && !sibling_flysky_format) ||
            (version < coretx::storage::oldest_format_version)) {
            return 3;
        }
        if (features::minimal_sender_ui && version > original_i6_arming_format &&
            version < original_i6_telemetry_format) return 3;
        if (version > pre_elrs_arming_format && version < elrs_arming_format) return 3;
    } else if (version != format_version) {
        return 3;
    }
    const auto source_format = OriginalI6 ? original_i6_legacy_format
        : Historical || LegacyT12 ? version : format_version;
    if (slot != index) {
        return 2;
    }
#ifndef CORETX_LEGACY_RADIO
    if constexpr (Historical && features::x9e) {
        if (!coretx::storage::detail::expanded_model(source_format)) {
            std::ranges::fill(std::span{data.model.outputs}.subspan(16), Output{});
            for (std::size_t bar = 8; bar < data.model.dashboard_channels.size(); ++bar) {
                data.model.dashboard_channels[bar] = static_cast<std::uint8_t>(bar + 1U);
            }
        }
    }
#endif
    std::uint8_t present{};
    in.field(present);
    in.field(data.baud_index);
    data.hardware_revision = source_format >= 15
                                 ? (static_cast<std::uint32_t>(present >> 1) |
                                    (static_cast<std::uint32_t>(data.baud_index >> 3) << 7))
                                 : review_required;
    if (source_format >= 15) {
        present &= 1U;
        data.baud_index &= 7U;
    } else if (present > 1) {
        return 2;
    }
    info.present = present != 0;
    in.word(info.generation);
    in.word(data.radio.transmitter.value);
    in.word(data.radio.receiver.value);
    std::uint8_t output{}, channel_mode{};
    in.field(output);
    in.field(channel_mode);
    if (source_format >= 15) {
        data.hardware_revision |= (static_cast<std::uint32_t>(output >> 2) << 12) |
                                  (static_cast<std::uint32_t>(channel_mode >> 1) << 18);
        output &= 3U;
        channel_mode &= 1U;
    }
    data.radio.output = static_cast<RadioOutput>(output);
    data.radio.channel_mode = static_cast<afhds2a::ChannelMode>(channel_mode);
#ifdef CORETX_LEGACY_RADIO
    const bool rx_voltage = source_format >= previous_format_version && !LegacyT12;
#else
    const bool rx_voltage = (source_format >= previous_format_version ||
                             (features::x9e && source_format >= 17)) && !LegacyT12;
#endif
    for (auto& ch : std::span{data.name}.first<Name{}.size() - 1>()) {
        ch = static_cast<char>(in.byte());
    }
    const auto name_end = in.byte();
    if (!rx_voltage && name_end != 0) {
        return 2;
    }
    data.name.back() = 0;
    bool has_output_names{};
    if constexpr (OriginalI6) data.model.telemetry_dashboard = {};
    data.model.rx_voltage_instance = rx_voltage ? name_end : 0;
    if constexpr (features::output_names) data.model.clear_output_names();
    const bool telemetry_layout = native_telemetry_layout && source_format >= telemetry_format_version;
    const bool i6_telemetry_layout = (OriginalI6 || features::minimal_sender_ui) &&
                                      version >= original_i6_telemetry_format;
    const bool packed_controls = (telemetry_layout &&
                                 (features::x9e || source_format >= pre_switch_labels_format)) ||
                                (OriginalI6 ? version >= original_i6_arming_format
                                            : source_format >= elrs_arming_format);
    bool sbus{};
    const bool has_receiver_output = receiver_output_layout &&
        (OriginalI6 ? version >= original_i6_receiver_output_format : source_format >= receiver_output_format);
    if (!coretx::storage::detail::transfer_model_counts(in, data.model, has_receiver_output ? &sbus : nullptr)) {
        return 2;
    }
    if constexpr (LegacyT12) {
        if (data.model.inputs.size() > 16 || data.model.mixes.size() > 24) {
            return 2;
        }
    }
    if (!coretx::storage::detail::transfer_model_lines<!Historical && !LegacyT12>(
            in, data.model, source_format >= 8, source_format >= 11, source_format,
            source_format >= full_favorites_format_version && native_telemetry_layout) ||
        !coretx::storage::detail::transfer_model_extension<!Historical && !LegacyT12>(
            in, data.model, source_format, telemetry_layout) ||
        !coretx::storage::detail::transfer_multiswitch(in, data.model, source_format >= 8,
                                                       source_format >= 12) ||
        !coretx::storage::detail::transfer_dashboard_options(in, data.model, source_format >= 7,
            rx_voltage, telemetry_layout || i6_telemetry_layout,
            features::output_names && source_format >= output_names_format
                ? &has_output_names : nullptr,
            !features::minimal_sender_ui && source_format >= elrs_bind_format) ||
        !(packed_controls
              ? coretx::storage::detail::transfer_native_multiswitch_controls(in, data.model, source_format)
              : coretx::storage::detail::transfer_multiswitch_controls(in, data.model, source_format)) ||
        !models::transfer_curves(in, data.model, source_format >= 8) ||
#ifdef CORETX_LEGACY_RADIO
        !coretx::storage::detail::transfer_tank(in, data.model, source_format >= 9,
                                                source_format >= 10)) {
#else
        !coretx::storage::detail::transfer_tank(
            in, data.model, source_format >= 9, source_format >= 10,
            coretx::storage::detail::expanded_model(source_format))) {
#endif
        return 2;
    }
    if constexpr (features::x9e) {
        for (auto& selection : data.model.auxiliary_rx_voltage()) {
            if (!Historical || source_format >= 19) {
                selection.source = static_cast<RxVoltageSource>(in.byte());
                selection.instance = in.byte();
            } else {
                selection = data.model.rx_voltage(0);
            }
        }
    }
    if constexpr (native_telemetry_layout && !OriginalI6) {
        if (!coretx::storage::detail::transfer_telemetry_dashboard(
                in, data.model.telemetry_dashboard, telemetry_layout, false,
                source_format == telemetry_format_version)) {
            return 2;
        }
        if constexpr (features::x9e) {
            if (!coretx::storage::detail::transfer_crsf_channel_blocks(
                    in, data.model, source_format >= channel_blocks_format_version,
                    source_format > elrs_bind_format)) {
                return 2;
            }
        }
    }
    data.radio.receiver_output = sbus ? afhds2a::ReceiverOutput::sbus : afhds2a::ReceiverOutput::ibus;
    if (has_output_names && !transfer_output_names(in, data.model)) return 2;
    if (!coretx::storage::detail::transfer_elrs_arming(
            in, data.model, OriginalI6 ? version >= original_i6_arming_format
                                      : source_format >= elrs_arming_format)) return 2;
    if (i6_telemetry_layout && !coretx::storage::detail::transfer_telemetry_dashboard(
            in, data.model.telemetry_dashboard, true, false, true)) return 2;
    if constexpr (features::minimal_sender_ui) {
        if (!i6_telemetry_layout) data.model.telemetry_dashboard = {};
    }
    if constexpr (OriginalI6) {
        auto& condition = data.model.elrs_arming.condition;
        const auto index = condition.index();
        if (index != dashboard_switch_index && index >= legacy_physical_switch_count &&
            (index < legacy_physical_switch_count + trim_count ||
             index >= legacy_physical_switch_count + trim_count + legacy_logical_switch_count)) return 2;
        condition.set_index(coretx::storage::detail::decode_switch_index(index, source_format));
    }
    const auto label_format = switch_labels_format(source_format);
    if (!coretx::storage::detail::transfer_switch_labels(
            in, data.model, label_format > pre_switch_labels_format,
            label_format > pre_switch_labels_format + 1)) return 2;
    if (!std::all_of(record.begin() + static_cast<std::ptrdiff_t>(in.position),
                     record.end() - 4, [](auto b) { return b == 0xFF; })) {
        return 2;
    }
    const bool dashboard_format = version >=
        (OriginalI6 ? original_i6_arming_format : elrs_arming_format);
    if (!dashboard_format && uses_dashboard_switch(data.model)) return 2;
    if (coretx::validate(data.model).code == ErrorCode::tank_unavailable) {
        return 4;
    }
    if (!valid_data(data, transmitter)) {
        return 2;
    }
    info.name = data.name;
    info.checksum = checksum;
    info.valid = true;
    return 1;
}
} // namespace coretx::firmware::models
