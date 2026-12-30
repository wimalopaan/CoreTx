// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <bit>
#include <type_traits>

namespace coretx::storage {
namespace detail {

inline constexpr std::uint32_t magic = 0x53434352; // Little-endian "RCCS".
inline constexpr std::size_t checksum_offset = 12;
struct Writer {
    std::span<std::uint8_t> bytes;
    std::size_t position{};
    bool good{true};

    constexpr void field(const std::uint8_t value) noexcept {
        if (position == bytes.size()) {
            good = false;
        } else {
            bytes[position++] = value;
        }
    }
    constexpr void field(const std::uint16_t value) noexcept {
        field(static_cast<std::uint8_t>(value & 0xFFU));
        field(static_cast<std::uint8_t>(value >> 8));
    }
    constexpr void word(const std::uint32_t value) noexcept {
        field(static_cast<std::uint16_t>(value & 0xFFFFU));
        field(static_cast<std::uint16_t>(value >> 16));
    }
    constexpr void field(const bool value) noexcept { field(std::uint8_t{value}); }

    template <typename Enum>
        requires std::is_enum_v<Enum>
    constexpr void field(const Enum& value) noexcept {
        field(static_cast<std::uint8_t>(value));
    }
    template <typename Value>
        requires requires { Value::minimum; }
    constexpr void field(const Value value) noexcept {
        static_assert(sizeof(value.value()) <= 2);
        if constexpr (sizeof(value.value()) == 1) {
            field(static_cast<std::uint8_t>(value.value()));
        } else {
            field(static_cast<std::uint16_t>(value.value()));
        }
    }
};

struct Reader {
    std::span<const std::uint8_t> bytes;
    std::size_t position{};
    bool good{true};
    std::size_t error_offset{};

#if defined(CORETX_KL16_FLASH_OPTIMIZATIONS) && CORETX_KL16_FLASH_OPTIMIZATIONS
    [[gnu::noinline]]
#endif
    constexpr void reject(const std::size_t offset) noexcept {
        if (good) {
            error_offset = offset;
            good = false;
        }
    }
    [[nodiscard]] constexpr std::uint8_t byte() noexcept {
        if (position == bytes.size()) {
            reject(position);
            return 0;
        }
        return bytes[position++];
    }
    constexpr void field(std::uint8_t& value) noexcept { value = byte(); }
    constexpr void field(std::uint16_t& value) noexcept {
        const auto low = byte();
        const auto high = byte();
        value = static_cast<std::uint16_t>(low | (static_cast<std::uint16_t>(high) << 8));
    }
    constexpr void word(std::uint32_t& value) noexcept {
        std::uint16_t low{};
        std::uint16_t high{};
        field(low);
        field(high);
        value = low | (static_cast<std::uint32_t>(high) << 16);
    }
    constexpr void field(bool& value) noexcept {
        const auto raw = byte();
        if (raw > 1) {
            reject(position - 1);
        }
        value = raw != 0;
    }
    template <typename Enum>
        requires std::is_enum_v<Enum>
    constexpr void field(Enum& value) noexcept {
        const auto raw = byte();
        if constexpr (std::is_signed_v<std::underlying_type_t<Enum>>) {
            const auto signed_value =
                raw < 128 ? static_cast<std::int32_t>(raw) : static_cast<std::int32_t>(raw) - 256;
            value = static_cast<Enum>(signed_value);
        } else {
            value = static_cast<Enum>(raw);
        }
    }
    template <typename Value>
        requires requires { Value::minimum; }
    constexpr void field(Value& value) noexcept {
        static_assert(sizeof(value.value()) <= 2);
        const auto offset = position;
        std::uint16_t raw{};
        if constexpr (sizeof(value.value()) == 1) {
            raw = byte();
        } else {
            field(raw);
        }
        constexpr std::int32_t modulus = sizeof(value.value()) == 1 ? 256 : 65536;
        const auto signed_value = raw < (modulus / 2) ? static_cast<std::int32_t>(raw)
                                                      : static_cast<std::int32_t>(raw) - modulus;
        if (!value.try_set(signed_value)) {
            reject(offset);
        }
    }
};

// Lets the codec use model and setup objects that do not live in one State.
template <typename ModelType, typename SetupType> struct StateView {
    ModelType& model;
    SetupType& setup;
};

namespace packed_model {
inline constexpr std::size_t input_bytes = 7;
inline constexpr std::size_t mix_bytes = 6;
inline constexpr std::size_t output_bytes = 5;
inline constexpr unsigned flag_bits = 1;
inline constexpr unsigned source_kind_bits = 2;
inline constexpr unsigned source_index_bits = 5;
inline constexpr unsigned condition_index_bits = 5;
inline constexpr unsigned position_bits = 4;
// Format 11 combines source kind and index as well as condition index and position, which
// makes room for M11..M48 without enlarging the lines.
inline constexpr unsigned source_code_bits = source_kind_bits + source_index_bits;
inline constexpr unsigned condition_code_bits = condition_index_bits + position_bits;
inline constexpr unsigned switch_positions = 9;
inline constexpr unsigned binary_condition_code = switch_count * switch_positions;
// Format 13: analog 0..31, input 32..47, maximum 48..63, switch 64..127.
// Formats 11/12: analog 0..15, input 16..31, maximum 32..63, switch 64..127.
inline constexpr std::uint8_t input_code = 32;
inline constexpr std::uint8_t maximum_code = 48;
inline constexpr std::uint8_t switch_code = 64;
inline constexpr auto legacy_switch_count = legacy_physical_switch_count + trim_count;
inline constexpr auto wire_multiswitch_base = legacy_switch_count + legacy_logical_switch_count;
static_assert((analog_count <= input_code) &&
              (input_count <= (firmware::features::x9e ? 64 : maximum_code - input_code)));
static_assert((binary_condition_code + (condition_count - switch_count) * 2) <=
              (1U << condition_code_bits));
static_assert(static_cast<int>(SwitchPosition::pos6) + 2 == switch_positions);
static_assert(wire_multiswitch_base + multiswitch_switch_count <=
              ((1U << source_code_bits) - switch_code - 1));
inline constexpr unsigned input_destination_bits = 3;
inline constexpr unsigned output_destination_bits = 4;
inline constexpr unsigned side_bits = 2;
inline constexpr unsigned trim_bits = 3;
inline constexpr unsigned multiplex_bits = 2;
inline constexpr unsigned byte_bits = std::numeric_limits<std::uint8_t>::digits;
inline constexpr std::size_t native_input_bytes = firmware::features::x9e ? 8 : input_bytes;
inline constexpr std::size_t dashboard_bytes = Model{}.dashboard_channels.size();
inline constexpr std::size_t logical_bytes =
    firmware::features::x9e ? (logical_switch_count * 41U) / 8U : logical_switch_count * 7U;
} // namespace packed_model

[[nodiscard]] constexpr bool old_x9e_controls(const std::uint16_t format) noexcept {
    return firmware::features::x9e && format < x9e_expanded_controls_format;
}

constexpr std::uint8_t encode_switch_index(const std::uint8_t index,
                                            const std::uint16_t format) noexcept {
    if (index == dashboard_switch_index) return index;
    if (old_x9e_controls(format) && index >= legacy_physical_switch_count) {
        return index < physical_switch_count ? std::uint8_t{255}
            : static_cast<std::uint8_t>(index - physical_switch_count + legacy_physical_switch_count);
    }
    return index;
}

constexpr std::uint8_t decode_switch_index(const std::uint8_t index,
                                            const std::uint16_t format) noexcept {
    if (index == dashboard_switch_index) return index;
    if (!old_x9e_controls(format)) return index;
    if (index >= 10 && index < legacy_physical_switch_count) {
        return std::numeric_limits<std::uint8_t>::max();
    }
    if (index >= legacy_physical_switch_count) {
        const auto offset = physical_switch_count - legacy_physical_switch_count;
        return index < condition_count - offset ? static_cast<std::uint8_t>(index + offset)
                                                : std::uint8_t{255};
    }
    return index;
}
#ifndef CORETX_LEGACY_RADIO
[[nodiscard]] constexpr bool expanded_model(const std::uint16_t format) noexcept {
    return firmware::features::x9e && format >= 18;
}
#endif
inline constexpr std::size_t maximum_base_payload =
    2 + calibration_count * 8 + max_input_lines * packed_model::native_input_bytes +
    max_mix_lines * packed_model::mix_bytes + channel_count * packed_model::output_bytes +
    packed_model::dashboard_bytes + packed_model::logical_bytes +
    multiswitch_page_count * 51 + 1 +
    multiswitch_page_count * multiswitch_function_count * sizeof(MultiSwitchControl) + trim_count +
    1 + curve_count * 8 + max_input_lines + max_mix_lines + 5 + firmware::features::x9e +
    (max_mix_lines + 3) / 4 + 1 + 3 * telemetry::dashboard_pin_capacity + firmware::features::x9e + 2;
static_assert(header_size + maximum_base_payload <= slot_size);
inline constexpr std::size_t maximum_payload = firmware::features::switch_labels
    ? std::min(slot_size - header_size,
               maximum_base_payload + 2 + physical_switch_count * (1 + SwitchLabels::positions) *
                                              (1 + multiswitch_label_length))
    : maximum_base_payload;

template <typename Archive> class PackedFields {
  public:
    constexpr PackedFields(Archive& archive, const std::size_t bytes) noexcept
        : archive_(archive), start_(archive.position), bytes_(bytes) {
        if constexpr (std::is_same_v<Archive, Reader>) {
            for (std::size_t i{0}; i < bytes_; ++i) {
                word_ |= std::uint64_t{archive_.byte()} << (i * packed_model::byte_bits);
            }
        }
    }
    template <typename Value> constexpr void field(const unsigned width, Value& value) noexcept {
        using Type = std::remove_cv_t<Value>;
        if constexpr (std::is_same_v<Archive, Reader>) {
            const auto raw = get(width);
            if constexpr (requires { Type::minimum; }) {
                if (!value.try_set(Type::minimum + static_cast<std::int32_t>(raw))) {
                    archive_.reject(start_);
                }
            } else {
                value = static_cast<Type>(raw);
            }
        } else {
            if constexpr (requires { Type::minimum; }) {
                put(width, static_cast<std::uint64_t>(value.value() - Type::minimum));
            } else {
                put(width, static_cast<std::uint64_t>(value));
            }
        }
    }
    template <typename Value>
        requires requires { std::remove_cv_t<Value>::minimum; }
    constexpr void field(Value& value) noexcept {
        using Type = std::remove_cv_t<Value>;
        constexpr auto range = static_cast<std::uint32_t>(Type::maximum - Type::minimum);
        field(std::bit_width(range), value);
    }
    constexpr bool finish() noexcept {
        if constexpr (std::is_same_v<Archive, Reader>) {
            if ((word_ >> used_) != 0) {
                archive_.reject(start_);
            }
        } else {
            for (std::size_t i{0}; i < bytes_; ++i) {
                archive_.field(static_cast<std::uint8_t>(word_ >> (i * packed_model::byte_bits)));
            }
        }
        return archive_.good;
    }

  private:
    // Keep the 64-bit shifts shared across field types on Cortex-M0.
    [[gnu::noinline]] constexpr std::uint32_t get(const unsigned width) noexcept {
        const auto mask = (std::uint64_t{1} << width) - 1;
        const auto raw = static_cast<std::uint32_t>((word_ >> used_) & mask);
        used_ += width;
        return raw;
    }
    [[gnu::noinline]] constexpr void put(const unsigned width, const std::uint64_t raw) noexcept {
        const auto mask = (std::uint64_t{1} << width) - 1;
        if (raw > mask) {
            archive_.good = false;
        }
        word_ |= (raw & mask) << used_;
        used_ += width;
    }
    Archive& archive_;
    const std::size_t start_;
    const std::size_t bytes_;
    std::uint64_t word_{};
    unsigned used_{};
};

constexpr std::uint8_t source_input_code(const std::uint16_t version) noexcept {
    return version >= 13 ? packed_model::input_code : 16;
}

constexpr std::uint8_t source_maximum_code(const std::uint16_t version) noexcept {
#ifdef CORETX_LEGACY_RADIO
    return version >= 13 ? packed_model::maximum_code : 32;
#else
    return expanded_model(version) ? 96 : version >= 13 ? packed_model::maximum_code : 32;
}

constexpr std::uint8_t source_switch_code(const std::uint16_t version) noexcept {
    return expanded_model(version) ? 97 : packed_model::switch_code;
#endif
}

template <bool CurrentOnly = false>
constexpr std::uint8_t source_code(const Source& source,
                                   const std::uint16_t version = format_version) noexcept {
    namespace bits = packed_model;
    const auto format = CurrentOnly ? format_version : version;
    if (source.kind == SourceKind::switch_position && source.index == dashboard_switch_index) {
#ifdef CORETX_LEGACY_RADIO
        return 127;
#else
        return expanded_model(format) ? static_cast<std::uint8_t>(source_switch_code(format) +
                                                                  dashboard_switch_index)
                                      : 127;
#endif
    }
#ifndef CORETX_LEGACY_RADIO
    const auto switch_code = source_switch_code(format);
#endif
    unsigned base{};
    unsigned limit{};
    switch (source.kind) {
    case SourceKind::analog:
        limit = source_input_code(format);
        break;
    case SourceKind::input:
        base = source_input_code(format);
        limit = source_maximum_code(format) - base;
        break;
    case SourceKind::maximum:
        base = source_maximum_code(format);
#ifdef CORETX_LEGACY_RADIO
        limit = bits::switch_code - base;
#else
        limit = switch_code - base;
#endif
        break;
    case SourceKind::switch_position:
#ifdef CORETX_LEGACY_RADIO
        base = bits::switch_code;
        limit = (1U << bits::source_code_bits) - bits::switch_code;
#else
        base = switch_code;
        limit = expanded_model(format) ? condition_count : (1U << bits::source_code_bits) - base;
#endif
        break;
    }
    // An unrepresentable source exceeds the field and fails the write.
    auto index = static_cast<std::size_t>(source.index);
#ifdef CORETX_LEGACY_RADIO
    if (source.kind == SourceKind::switch_position && multiswitch_index(index)) {
#else
    if (!expanded_model(format) && source.kind == SourceKind::switch_position &&
        multiswitch_index(index)) {
#endif
        index = index - multiswitch_switch_base + bits::wire_multiswitch_base;
    } else if (source.kind == SourceKind::switch_position) {
        index = encode_switch_index(source.index, format);
    }
#ifdef CORETX_LEGACY_RADIO
    return static_cast<std::uint8_t>(index < limit ? base + index : 1U << bits::source_code_bits);
#else
    return static_cast<std::uint8_t>(index < limit ? base + index
        : expanded_model(format) ? 255U : 1U << bits::source_code_bits);
#endif
}

template <bool CurrentOnly = false>
constexpr void decode_source(const std::uint8_t code, Source& source,
                             const std::uint16_t version = format_version) noexcept {
    namespace bits = packed_model;
    const auto format = CurrentOnly ? format_version : version;
#ifdef CORETX_LEGACY_RADIO
    if (code == 127) {
#else
    if (code == (expanded_model(format) ? source_switch_code(format) + dashboard_switch_index : 127)) {
#endif
        source.kind = SourceKind::switch_position;
        source.index = dashboard_switch_index;
        return;
    }
    std::uint8_t base{};
    if (code < source_input_code(format)) {
        source.kind = SourceKind::analog;
    } else if (code < source_maximum_code(format)) {
        source.kind = SourceKind::input;
        base = source_input_code(format);
#ifdef CORETX_LEGACY_RADIO
    } else if (code < bits::switch_code) {
#else
    } else if (code < source_switch_code(format)) {
#endif
        source.kind = SourceKind::maximum;
        base = source_maximum_code(format);
    } else {
        source.kind = SourceKind::switch_position;
#ifdef CORETX_LEGACY_RADIO
        base = bits::switch_code;
#else
        base = source_switch_code(format);
#endif
    }
    source.index = static_cast<std::uint8_t>(code - base);
#ifdef CORETX_LEGACY_RADIO
    if (source.kind == SourceKind::switch_position && source.index >= bits::wire_multiswitch_base) {
#else
    if (!expanded_model(format) && source.kind == SourceKind::switch_position &&
        source.index >= bits::wire_multiswitch_base) {
#endif
        source.index = static_cast<std::uint8_t>(source.index - bits::wire_multiswitch_base +
                                                 multiswitch_switch_base);
    } else if (source.kind == SourceKind::switch_position) {
        source.index = decode_switch_index(source.index, format);
    }
}

constexpr std::uint16_t condition_code(const Condition& condition,
                                        const std::uint16_t format = format_version) noexcept {
    namespace bits = packed_model;
    if (condition.index() == dashboard_switch_index) {
        return condition.position() == SwitchPosition::up ? 510
             : condition.position() == SwitchPosition::down ? 511
             : 1U << bits::condition_code_bits;
    }
    const auto physical = old_x9e_controls(format) ? bits::legacy_switch_count : switch_count;
    auto index = encode_switch_index(condition.index(), format);
#ifndef CORETX_LEGACY_RADIO
    if (old_x9e_controls(format) && !expanded_model(format) && multiswitch_index(condition.index())) {
        index = static_cast<std::uint8_t>(condition.index() - multiswitch_switch_base +
                                          bits::wire_multiswitch_base);
    }
#endif
    const auto position = static_cast<int>(condition.position()) + 1;
    if ((index < physical) && (position >= 0) &&
        (position < static_cast<int>(bits::switch_positions))) {
        return static_cast<std::uint16_t>(index * bits::switch_positions +
                                          static_cast<unsigned>(position));
    }
    if ((index >= physical) && (condition.index() < condition_count) && index != 255 &&
        ((condition.position() == SwitchPosition::up) ||
         (condition.position() == SwitchPosition::down))) {
        return static_cast<std::uint16_t>(physical * bits::switch_positions +
                                          (index - physical) * 2U +
                                          (condition.position() == SwitchPosition::down ? 1U : 0U));
    }
    // An unrepresentable condition exceeds the field and fails the write.
    return 1U << bits::condition_code_bits;
}

constexpr void decode_condition(const std::uint16_t code, Condition& condition,
                                const std::uint16_t format = format_version) noexcept {
    namespace bits = packed_model;
    if (code >= 510) {
        condition.set_index(dashboard_switch_index);
        condition.set_position(code == 510 ? SwitchPosition::up : SwitchPosition::down);
        return;
    }
    const auto physical = old_x9e_controls(format) ? bits::legacy_switch_count : switch_count;
    const auto binary_base = physical * bits::switch_positions;
    if (code < binary_base) {
        condition.set_index(static_cast<std::uint8_t>(code / bits::switch_positions));
        condition.set_position(
            static_cast<SwitchPosition>(static_cast<int>(code % bits::switch_positions) - 1));
    } else {
        const auto binary = static_cast<unsigned>(code - binary_base);
        // Unused codes decode to an invalid index and are rejected by validation.
        condition.set_index(binary < (condition_count - switch_count) * 2U
                                ? static_cast<std::uint8_t>(physical + binary / 2)
                                : std::numeric_limits<std::uint8_t>::max());
        condition.set_position((binary % 2) != 0 ? SwitchPosition::down : SwitchPosition::up);
    }
}

constexpr void expand_legacy_condition_index(std::uint8_t& index) noexcept {
    if (index == dashboard_switch_index) return;
#ifdef CORETX_LEGACY_RADIO
    if constexpr (firmware::features::t12) {
#else
    if constexpr (firmware::features::t12 || firmware::features::x9e) {
#endif
        if (index >= packed_model::wire_multiswitch_base) {
            index = index < packed_model::wire_multiswitch_base + multiswitch_switch_count
                        ? static_cast<std::uint8_t>(index - packed_model::wire_multiswitch_base +
                                                    multiswitch_switch_base)
                        : std::numeric_limits<std::uint8_t>::max();
        }
    }
}

template <bool CurrentOnly = false, typename Archive, typename ModelType>
constexpr bool transfer_model_lines(Archive& archive, ModelType& model,
                                    const bool packed_curves = false,
                                    const bool multiswitch_switches = true,
                                    const std::uint16_t source_format = format_version,
                                    const bool compact_inputs = false) noexcept {
    namespace bits = packed_model;
#ifndef CORETX_LEGACY_RADIO
    const auto format = CurrentOnly ? format_version : source_format;
    const bool expanded = expanded_model(format);
#endif
    const bool separate_input_curves = firmware::features::x9e && compact_inputs;
    const auto common = [&](auto& fields, auto& destination, auto& source, auto& condition,
                            const unsigned destination_bits) constexpr {
        fields.field(destination_bits, destination);
        if (CurrentOnly || multiswitch_switches) {
            auto code = source_code<CurrentOnly>(source, source_format);
#ifdef CORETX_LEGACY_RADIO
            fields.field(bits::source_code_bits, code);
#else
            fields.field(bits::source_code_bits + expanded, code);
#endif
            if constexpr (!std::is_const_v<ModelType>) {
                decode_source<CurrentOnly>(code, source, source_format);
            }
        } else {
            fields.field(bits::source_kind_bits, source.kind);
            fields.field(bits::source_index_bits, source.index);
        }
        fields.field(bits::flag_bits, source.inverted);
        // The separate kind/index fields in formats 6..10 can encode analog
        // indices 16..31, but those were never valid sources in those formats.
        if ((source.kind == SourceKind::analog) &&
            (source.index >=
             source_input_code(CurrentOnly ? format_version : source_format))) {
            if constexpr (std::is_same_v<Archive, Reader>) {
                archive.reject(archive.position);
            } else {
                archive.good = false;
            }
        }
        auto enabled = condition.enabled();
        fields.field(bits::flag_bits, enabled);
        if (CurrentOnly || multiswitch_switches) {
            auto code = condition_code(condition, source_format);
            fields.field(bits::condition_code_bits, code);
            if constexpr (!std::is_const_v<ModelType>) {
                decode_condition(code, condition, source_format);
                auto index = condition.index();
#ifdef CORETX_LEGACY_RADIO
                if (!CurrentOnly && source_format < 16) {
#else
                if (!CurrentOnly && (source_format < 16 ||
                                     (firmware::features::x9e && !expanded))) {
#endif
                    if (index == dashboard_switch_index) {
                        // Fixed virtual index is independent of historical control layouts.
                    } else if (index >= bits::wire_multiswitch_base) {
                        expand_legacy_condition_index(index);
                    } else {
                        index = decode_switch_index(index, source_format);
                    }
                } else {
                    index = decode_switch_index(index, source_format);
                }
                condition.set_index(index);
            }
        } else {
            auto index = condition.index();
            fields.field(bits::condition_index_bits, index);
            auto position =
                static_cast<std::uint8_t>(static_cast<int>(condition.position()) + 1);
            fields.field(bits::position_bits, position);
            if constexpr (!std::is_const_v<ModelType>) {
                condition.set_index(index);
                condition.set_position(
                    static_cast<SwitchPosition>(static_cast<int>(position) - 1));
            }
        }
        auto inverted = condition.inverted();
        fields.field(bits::flag_bits, inverted);
        if constexpr (!std::is_const_v<ModelType>) {
            condition.set_enabled(enabled);
            condition.set_inverted(inverted);
            if (!CurrentOnly && !multiswitch_switches && old_x9e_controls(source_format)) {
                condition.set_index(decode_switch_index(condition.index(), source_format));
                if (source.kind == SourceKind::switch_position) {
                    source.index = decode_switch_index(source.index, source_format);
                }
            }
            // Older formats had no M switches; their indices stay invalid.
            if (!CurrentOnly && !multiswitch_switches) {
                if (condition.index() >= multiswitch_switch_base) {
                    condition.set_index(std::numeric_limits<std::uint8_t>::max());
                }
                if ((source.kind == SourceKind::switch_position) &&
                    (source.index >= multiswitch_switch_base)) {
                    source.index = std::numeric_limits<std::uint8_t>::max();
                }
            }
        }
    };
    for (auto& line : model.inputs) {
#ifdef CORETX_LEGACY_RADIO
        PackedFields fields{archive, bits::input_bytes};
        common(fields, line.destination, line.source, line.condition, bits::input_destination_bits);
#else
        PackedFields fields{archive, expanded && !separate_input_curves
                                         ? bits::native_input_bytes : bits::input_bytes};
        common(fields, line.destination, line.source, line.condition,
               expanded ? 6U : bits::input_destination_bits);
#endif
        fields.field(bits::side_bits, line.side);
        fields.field(bits::trim_bits, line.trim);
        fields.field(line.weight_percent);
        fields.field(line.offset_percent);
        fields.field(line.expo_percent);
        if ((CurrentOnly || packed_curves) && !separate_input_curves) {
            fields.field(3, line.curve);
        }
        if (!fields.finish()) {
            return false;
        }
    }
    if (separate_input_curves) {
        // The other input fields fit in seven bytes; pack curve references together.
        for (std::size_t start = 0; start < model.inputs.size(); start += 8) {
            const auto count = std::min<std::size_t>(8, model.inputs.size() - start);
            PackedFields fields{archive, (3 * count + 7) / 8};
            for (std::size_t i = 0; i < count; ++i) {
                fields.field(3, model.inputs[start + i].curve);
            }
            if (!fields.finish()) {
                return false;
            }
        }
    }
    for (auto& line : model.mixes) {
        PackedFields fields{archive, bits::mix_bytes};
#ifdef CORETX_LEGACY_RADIO
        common(fields, line.destination, line.source, line.condition, bits::output_destination_bits);
#else
        common(fields, line.destination, line.source, line.condition,
               bits::output_destination_bits + expanded);
#endif
        fields.field(bits::multiplex_bits, line.multiplex);
        fields.field(bits::flag_bits, line.carry_trim);
        fields.field(line.weight_percent);
        fields.field(line.offset_percent);
        if (CurrentOnly || packed_curves) {
            auto curve = static_cast<std::uint8_t>(line.curve & 3U);
            fields.field(2, curve);
            if constexpr (!std::is_const_v<ModelType>) {
                line.curve = curve;
            }
        }
        if (!fields.finish()) {
            return false;
        }
    }
#ifdef CORETX_LEGACY_RADIO
    for (auto& output : model.outputs) {
#else
    const auto outputs = firmware::features::x9e && !expanded ? 16U : model.outputs.size();
    for (auto& output : std::span{model.outputs}.first(outputs)) {
#endif
        PackedFields fields{archive, bits::output_bytes};
        fields.field(output.minimum_permille);
        fields.field(output.maximum_permille);
        fields.field(output.subtrim_permille);
        fields.field(bits::flag_bits, output.reversed);
        if (!fields.finish()) {
            return false;
        }
    }
    return archive.good;
}

template <typename Archive, typename Snapshot>
constexpr bool transfer_multiswitch(Archive& archive, Snapshot& model,
                                    const bool packed_labels = false,
                                    const bool layouts = false) noexcept {
    static_assert(multiswitch_function_count == 8 && multiswitch_label_length == 6,
                  "The stored MultiSwitch layout requires eight six-character labels");
    constexpr std::size_t characters_per_group = 8;
    constexpr auto label_group_count =
        multiswitch_function_count * multiswitch_label_length / characters_per_group;
    for (auto& page : model.multiswitch) {
        auto address = static_cast<std::uint16_t>(page.address);
        // Format 12: 9-bit address (256 = disabled), then two layout bits.
        if constexpr (std::is_const_v<Snapshot>) {
            if (layouts) {
                address = static_cast<std::uint16_t>((page.address < 0 ? 256U : address) |
                                                     (static_cast<unsigned>(page.layout) << 9));
            }
        }
        archive.field(address);
        archive.field(page.momentary);
        if (packed_labels) {
            for (std::size_t group{0}; group < label_group_count; ++group) {
                PackedFields fields{archive, 7};
                for (std::size_t i{0}; i < characters_per_group; ++i) {
                    const auto index = group * characters_per_group + i;
                    auto& label = page.labels[index / multiswitch_label_length];
                    fields.field(7, label[index % multiswitch_label_length]);
                }
                if (!fields.finish()) {
                    return false;
                }
            }
        } else {
            for (auto& label : page.labels) {
                for (auto& character : label) {
                    auto byte = static_cast<std::uint8_t>(character);
                    archive.field(byte);
                    if constexpr (!std::is_const_v<Snapshot>) {
                        character = static_cast<char>(byte);
                    }
                }
            }
        }
        if constexpr (!std::is_const_v<Snapshot>) {
            if (layouts) {
                if ((address & 0xF800U) != 0 || (address & 0x1FFU) > 256U) {
                    archive.reject(archive.position - (packed_labels ? 45 : 51));
                }
                page.layout = static_cast<MultiSwitchLayout>((address >> 9) & 3U);
                page.address =
                    (address & 0x1FFU) == 256U ? -1 : static_cast<std::int16_t>(address & 0x1FFU);
            } else {
                page.layout = MultiSwitchLayout::rows2_columns4;
                page.address = static_cast<std::int16_t>(address);
            }
        }
    }
    return archive.good;
}

template <typename Archive, typename ModelType>
constexpr bool transfer_model_counts(Archive& archive, ModelType& model,
                                     bool* const sbus = nullptr) noexcept {
    auto inputs = static_cast<std::uint8_t>(model.inputs.size());
    auto mixes = static_cast<std::uint8_t>(model.mixes.size());
    if constexpr (std::is_const_v<ModelType>) {
        if (sbus && *sbus) inputs |= 0x80U;
    }
    archive.field(inputs);
    archive.field(mixes);
    if constexpr (!std::is_const_v<ModelType>) {
        if (sbus) {
            *sbus = (inputs & 0x80U) != 0;
            inputs &= 0x7FU;
        }
        if (!model.inputs.try_resize(inputs) || !model.mixes.try_resize(mixes)) {
            archive.reject(0);
        }
    }
    return archive.good;
}

constexpr std::uint8_t logical_operand(const std::uint8_t operand, const LogicalFunction function,
                                       const std::uint16_t format, const bool writing) noexcept {
    if (!old_x9e_controls(format) || function == LogicalFunction::disabled) return operand;
    const auto offset = coretx::detail::boolean_function(function) ? 0U : analog_count;
    if (operand < offset) return operand;
    const auto index = static_cast<std::uint8_t>(operand - offset);
    const auto mapped = writing ? encode_switch_index(index, format)
                                : decode_switch_index(index, format);
    return mapped == 255 ? mapped : static_cast<std::uint8_t>(mapped + offset);
}

template <typename Archive, typename Snapshot>
constexpr bool transfer_expanded_logical(Archive& archive, Snapshot& model,
                                         const std::uint16_t format = format_version) noexcept {
    // Store the 41st bit of each entry in one shared byte per eight switches.
    for (std::size_t group = 0; group < logical_switch_count; group += 8U) {
        std::uint8_t high{};
        for (std::size_t i = 0; i < 8; ++i) {
            auto& line = model.logical_switches[group + i];
            PackedFields fields{archive, 5};
            fields.field(4, line.function);
            fields.field(1, line.inverted);
            auto a = logical_operand(line.a, line.function, format, true);
            auto b = logical_operand(line.b, line.function, format, true);
            fields.field(7, a);
            fields.field(7, b);
            auto position_a = static_cast<std::uint8_t>(static_cast<int>(line.position_a) + 1);
            auto position_b = static_cast<std::uint8_t>(static_cast<int>(line.position_b) + 1);
            fields.field(4, position_a);
            fields.field(4, position_b);
            fields.field(1, line.inverted_a);
            fields.field(1, line.inverted_b);
            const auto threshold = static_cast<unsigned>(line.threshold + resolution);
            auto low = static_cast<std::uint16_t>(threshold & 0x7FFU);
            fields.field(11, low);
            if (!fields.finish()) {
                return false;
            }
            if constexpr (std::is_const_v<Snapshot>) {
                high |= static_cast<std::uint8_t>((threshold >> 11U) << i);
            } else {
                line.a = logical_operand(a, line.function, format, false);
                line.b = logical_operand(b, line.function, format, false);
                line.position_a = static_cast<SwitchPosition>(static_cast<int>(position_a) - 1);
                line.position_b = static_cast<SwitchPosition>(static_cast<int>(position_b) - 1);
                line.threshold = static_cast<std::int16_t>(static_cast<int>(low) - resolution);
            }
        }
        archive.field(high);
        if constexpr (!std::is_const_v<Snapshot>) {
            for (std::size_t i = 0; i < 8; ++i) {
                auto& threshold = model.logical_switches[group + i].threshold;
                threshold = static_cast<std::int16_t>(threshold + ((high & (1U << i)) ? 2048 : 0));
            }
        }
    }
    return archive.good;
}

template <bool CurrentOnly = false, typename Archive, typename Snapshot>
constexpr bool
transfer_model_extension(Archive& archive, Snapshot& model,
                         const std::uint16_t source_format = format_version,
                         const bool compact_logical = false) noexcept {
#ifdef CORETX_LEGACY_RADIO
    for (auto& channel : model.dashboard_channels) {
#else
    const bool expanded = expanded_model(CurrentOnly ? format_version : source_format);
    const auto dashboard = firmware::features::x9e && !expanded ? 8U
                                                               : model.dashboard_channels.size();
    for (auto& channel : std::span{model.dashboard_channels}.first(dashboard)) {
#endif
        archive.field(channel);
    }
#ifdef CORETX_LEGACY_RADIO
    if (compact_logical) {
        return transfer_expanded_logical(archive, model, source_format);
    }
    const auto count = !CurrentOnly && source_format < 16 ? legacy_logical_switch_count
                                                         : logical_switch_count;
#else
    if constexpr (firmware::features::x9e) {
        if (expanded) {
            return transfer_expanded_logical(archive, model, source_format);
        }
    }
    if (compact_logical) {
        return transfer_expanded_logical(archive, model);
    }
    const bool legacy = !CurrentOnly && (source_format < 16 || firmware::features::x9e);
    const auto count = legacy ? legacy_logical_switch_count : logical_switch_count;
#endif
    for (std::size_t n{0}; n < count; ++n) {
        auto& line = model.logical_switches[n];
        auto function = static_cast<std::uint8_t>(static_cast<unsigned>(line.function) |
                                                  (line.inverted ? 0x80U : 0U));
        auto flags_a =
            static_cast<std::uint8_t>(static_cast<unsigned>(static_cast<int>(line.position_a) + 1) |
                                      (line.inverted_a ? 0x10U : 0U));
        auto flags_b =
            static_cast<std::uint8_t>(static_cast<unsigned>(static_cast<int>(line.position_b) + 1) |
                                      (line.inverted_b ? 0x10U : 0U));
        const auto operand = [&](auto& index) constexpr {
            auto stored = index;
            if constexpr (!std::is_same_v<Archive, Reader>) {
                if (old_x9e_controls(source_format)) {
                    if (coretx::detail::boolean_function(line.function) && multiswitch_index(index)) {
                        stored = static_cast<std::uint8_t>(index - multiswitch_switch_base +
                                                           packed_model::wire_multiswitch_base);
                    } else {
                        stored = logical_operand(index, line.function, source_format, true);
                    }
                }
                if (!CurrentOnly && (source_format < 13) &&
                    !coretx::detail::boolean_function(line.function)) {
                    if ((index >= 16) && (index < analog_count)) {
                        archive.good = false;
                    } else if (index >= analog_count) {
                        stored = static_cast<std::uint8_t>(index - analog_count + 16);
                    }
                }
            }
            archive.field(stored);
            if constexpr (std::is_same_v<Archive, Reader>) {
                if (!CurrentOnly && (source_format < 13) &&
                    !coretx::detail::boolean_function(
                        static_cast<LogicalFunction>(function & 0x7FU))) {
                    if (stored >= 16 + switch_count) {
                        archive.reject(archive.position - 1);
                    } else if (stored >= 16) {
                        stored = static_cast<std::uint8_t>(stored - 16 + analog_count);
                    }
                }
                index = stored;
            }
        };
        archive.field(function);
        operand(line.a);
        archive.field(flags_a);
        operand(line.b);
        archive.field(flags_b);
        auto threshold = static_cast<std::uint16_t>(line.threshold);
        archive.field(threshold);
        if constexpr (!std::is_const_v<Snapshot>) {
            if (((function & 0x7FU) > static_cast<unsigned>(LogicalFunction::srff)) ||
                ((flags_a & 0xEFU) > 8U) || ((flags_b & 0xEFU) > 8U)) {
                archive.reject(archive.position - 7);
            }
            line.function = static_cast<LogicalFunction>(function & 0x7FU);
#ifdef CORETX_LEGACY_RADIO
            if (!CurrentOnly && source_format < 16 &&
#else
            if (legacy &&
#endif
                coretx::detail::boolean_function(line.function)) {
                const auto expand = [&](std::uint8_t& operand) {
                    if (operand >= packed_model::wire_multiswitch_base) {
                        expand_legacy_condition_index(operand);
                    } else {
                        operand = decode_switch_index(operand, source_format);
                    }
                };
                expand(line.a);
                expand(line.b);
            } else if (!coretx::detail::boolean_function(line.function)) {
                line.a = logical_operand(line.a, line.function, source_format, false);
                line.b = logical_operand(line.b, line.function, source_format, false);
            }
            line.inverted = (function & 0x80U) != 0;
            line.position_a = static_cast<SwitchPosition>(static_cast<int>(flags_a & 0xFU) - 1);
            line.position_b = static_cast<SwitchPosition>(static_cast<int>(flags_b & 0xFU) - 1);
            line.inverted_a = (flags_a & 0x10U) != 0;
            line.inverted_b = (flags_b & 0x10U) != 0;
            line.threshold = static_cast<std::int16_t>(threshold);
        }
    }
    if constexpr (!std::is_const_v<Snapshot>) {
        for (auto i{count}; i < model.logical_switches.size(); ++i) {
            model.logical_switches[i] = {};
        }
    }
    return archive.good;
}

constexpr MultiSwitchControl encode_multiswitch_control(MultiSwitchControl control,
                                                        const std::uint16_t format,
                                                        bool& good) noexcept {
    if (old_x9e_controls(format)) {
        const auto condition = control.condition();
        const auto source = condition.enabled() ? encode_switch_index(condition.index(), format)
                                                : multiswitch_control::source_mask;
        if (source > multiswitch_control::source_mask ||
            (condition.enabled() && source == multiswitch_control::source_mask)) {
            good = false;
            return control;
        }
        const auto code = static_cast<unsigned>(source) |
            (static_cast<unsigned>(static_cast<int>(condition.position()) + 1) <<
             multiswitch_control::position_shift);
        control.bytes[0] = static_cast<std::uint8_t>(code);
        control.bytes[1] = static_cast<std::uint8_t>((control.bytes[1] & ~1U) | (code >> 8U));
    }
    return control;
}

constexpr bool decode_multiswitch_control(MultiSwitchControl& control,
                                          const std::uint16_t format) noexcept {
    if (!old_x9e_controls(format)) return true;
    const auto code = control.flags() & multiswitch_control::condition_mask;
    const auto index = static_cast<std::uint8_t>(code & multiswitch_control::source_mask);
    const auto position = static_cast<SwitchPosition>(static_cast<int>(code >> 5U) - 1);
    if (index == multiswitch_control::source_mask) {
        return valid_switch_position(position) &&
               control.set_condition({false, 0, position,
                                      (control.flags() & multiswitch_control::inverted) != 0});
    }
    return index < packed_model::wire_multiswitch_base &&
           control.set_condition({true, decode_switch_index(index, format), position,
                                  (control.flags() & multiswitch_control::inverted) != 0});
}

template <typename Archive, typename Snapshot>
constexpr bool transfer_multiswitch_controls(Archive& archive, Snapshot& model,
                                             const std::uint16_t format = format_version) noexcept {
    for (auto& page : model.multiswitch) {
        for (auto& control : page.controls) {
            if constexpr (firmware::features::x9e && std::is_const_v<Snapshot>) {
                const auto wire = encode_multiswitch_control(control, format, archive.good);
                for (auto byte : wire.bytes) archive.field(byte);
            } else {
                for (auto& byte : control.bytes) archive.field(byte);
                if constexpr (firmware::features::x9e) {
                    if (!decode_multiswitch_control(control, format)) {
                        archive.reject(archive.position - 3);
                    }
                }
            }
        }
    }
    for (auto& trim : model.trims) {
        archive.field(trim);
    }
    archive.field(model.trim_switches);
    return archive.good;
}

template <typename Archive, typename Snapshot>
constexpr bool transfer_native_multiswitch_controls(
    Archive& archive, Snapshot& model, const std::uint16_t format = format_version) noexcept {
    for (auto& page : model.multiswitch) {
        for (std::size_t group{}; group < page.controls.size(); group += 4) {
            const auto transfer_group = [&](auto controls) constexpr {
                for (auto& control : controls) {
                    archive.field(control.bytes[0]);
                    archive.field(control.bytes[2]);
                }
                PackedFields fields{archive, 3};
                for (auto& control : controls) fields.field(6, control.bytes[1]);
                return fields.finish();
            };
            auto controls = std::span{page.controls}.subspan(group, 4);
            if constexpr (firmware::features::x9e && std::is_const_v<Snapshot>) {
                if (old_x9e_controls(format)) {
                    std::array<MultiSwitchControl, 4> wire{};
                    std::ranges::transform(controls, wire.begin(), [&](const auto& control) {
                        return encode_multiswitch_control(control, format, archive.good);
                    });
                    if (!transfer_group(std::span<const MultiSwitchControl>{wire})) return false;
                    continue;
                }
            }
            if (!transfer_group(controls)) return false;
            if constexpr (firmware::features::x9e && !std::is_const_v<Snapshot>) {
                for (auto& control : controls) {
                    if (!decode_multiswitch_control(control, format)) {
                        archive.reject(archive.position - 11);
                    }
                }
            }
        }
    }
    for (auto& trim : model.trims) {
        archive.field(trim);
    }
    archive.field(model.trim_switches);
    return archive.good;
}

template <typename Archive, typename Snapshot>
constexpr bool transfer_dashboard_options(Archive& archive, Snapshot& model,
                                          const bool sound_options = true,
                                          const bool rx_voltage = false,
                                          const bool telemetry_page = false,
                                          bool* const has_output_names = nullptr,
                                          const bool elrs_bind_option = false) noexcept {
    // Format 6 has no mute bit, so its feedback remains enabled.
    const auto source = rx_voltage ? static_cast<unsigned>(model.rx_voltage_source) : 0U;
    auto flags = static_cast<std::uint8_t>((model.crsf_dashboard ? 1U : 0U) |
                                          (model.multiswitch_beep ? 0U : 2U) | (source << 2) |
                                          (telemetry_page && model.telemetry_dashboard.enabled
                                               ? 16U : 0U) |
                                          (elrs_bind_option && model.elrs_bind_dashboard ? 32U : 0U));
    if constexpr (std::is_const_v<Snapshot>) {
        if (has_output_names) {
            if (*has_output_names) flags |= 0x80U;
            if (model.output_dashboard_enabled()) flags |= 0x40U;
        }
    }
    archive.field(flags);
    if constexpr (!std::is_const_v<Snapshot>) {
        if constexpr (firmware::features::output_names) {
            model.set_output_dashboard_enabled(has_output_names && (flags & 0x40U) != 0);
        }
        if (has_output_names) {
            *has_output_names = (flags & 0x80U) != 0;
            flags &= 0x3FU;
        }
        model.elrs_bind_dashboard = elrs_bind_option && (flags & 32U) != 0;
        if (elrs_bind_option) flags &= 0xDFU;
        if (flags > (telemetry_page ? 31U : rx_voltage ? 15U : sound_options ? 3U : 1U)) {
            archive.reject(archive.position - 1);
        }
        model.crsf_dashboard = (flags & 1U) != 0;
        if (telemetry_page) {
            model.telemetry_dashboard.enabled = (flags & 16U) != 0;
        }
        model.multiswitch_beep = (flags & 2U) == 0;
        model.rx_voltage_source = rx_voltage ? static_cast<RxVoltageSource>((flags >> 2) & 3U)
                                             : RxVoltageSource::automatic;
    }
    return archive.good;
}

template <typename Archive, typename Snapshot>
constexpr bool transfer_curves(Archive& archive, Snapshot& model, const bool curve_options,
                               const bool line_selections = true) noexcept {
    if (!curve_options) {
        if constexpr (!std::is_const_v<Snapshot>) {
            model.curves.fill(Curve{});
            for (auto& line : model.inputs) {
                line.curve = 0;
            }
            for (auto& line : model.mixes) {
                line.curve = 0;
            }
        }
        return archive.good;
    }
    for (auto& curve : model.curves) {
        const auto coordinate = [&](auto& value) constexpr {
            auto byte = static_cast<std::uint8_t>(value);
            archive.field(byte);
            if constexpr (!std::is_const_v<Snapshot>) {
                value = static_cast<std::int8_t>(byte < 128 ? static_cast<int>(byte)
                                                            : static_cast<int>(byte) - 256);
            }
        };
        for (auto& x : curve.x) {
            coordinate(x);
        }
        for (auto& y : curve.y) {
            coordinate(y);
        }
    }
    if (line_selections) {
        for (auto& line : model.inputs) {
            archive.field(line.curve);
        }
        for (auto& line : model.mixes) {
            archive.field(line.curve);
        }
    }
    return archive.good;
}

template <typename Archive, typename Snapshot>
constexpr bool transfer_tank(Archive& archive, Snapshot& model, const bool enabled = true,
#ifdef CORETX_LEGACY_RADIO
                             const bool third_motor = true) noexcept {
#else
                             const bool third_motor = true,
                             const bool expanded = firmware::features::x9e) noexcept {
#endif
    if (!enabled) {
        if constexpr (!std::is_const_v<Snapshot>) {
            model.tank = {};
            for (auto& line : model.mixes) {
                line.role = MixRole::manual;
            }
        }
        return archive.good;
    }
#ifdef CORETX_LEGACY_RADIO
    PackedFields fields{archive, 4};
#else
    PackedFields fields{archive, expanded ? 5U : 4U};
#endif
    fields.field(1, model.tank.enabled);
#ifdef CORETX_LEGACY_RADIO
    fields.field(3, model.tank.drive_input);
    fields.field(3, model.tank.steering_input);
    fields.field(4, model.tank.left_channel);
    fields.field(4, model.tank.right_channel);
#else
    fields.field(expanded ? 6U : 3U, model.tank.drive_input);
    fields.field(expanded ? 6U : 3U, model.tank.steering_input);
    fields.field(expanded ? 5U : 4U, model.tank.left_channel);
    fields.field(expanded ? 5U : 4U, model.tank.right_channel);
#endif
    fields.field(7, model.tank.steering_percent);
    fields.field(5, model.tank.hysteresis_percent);
    // A clear bit preserves reversal for existing format-9 records.
    bool reversal_disabled = !model.tank.reverse_steering;
    fields.field(1, reversal_disabled);
    if (third_motor) {
        fields.field(1, model.tank.third_motor);
        fields.field(3, model.tank.third_curve);
    }
    if (!fields.finish()) {
        return false;
    }
    if constexpr (!std::is_const_v<Snapshot>) {
        model.tank.reverse_steering = !reversal_disabled;
    }
    if (third_motor) {
        PackedFields motor{archive, 1};
#ifdef CORETX_LEGACY_RADIO
        motor.field(4, model.tank.third_channel);
#else
        motor.field(expanded ? 5U : 4U, model.tank.third_channel);
#endif
        if (!motor.finish()) {
            return false;
        }
    } else if constexpr (!std::is_const_v<Snapshot>) {
        model.tank.third_motor = false;
        model.tank.third_channel = TankMixer{}.third_channel;
        model.tank.third_curve = 0;
    }
    for (std::size_t group{0}; group < model.mixes.size(); group += 4) {
        PackedFields roles{archive, 1};
        for (auto i{group}; (i < group + 4) && (i < model.mixes.size()); ++i) {
            // The reserved third channel identifies its drive role without another role bit.
            auto role = model.mixes[i].role == MixRole::tank_third ? MixRole::tank_drive
                                                                   : model.mixes[i].role;
            roles.field(2, role);
            if constexpr (!std::is_const_v<Snapshot>) {
                model.mixes[i].role =
                    third_motor && model.tank.third_motor &&
                            (model.mixes[i].destination == model.tank.third_channel) &&
                            (role == MixRole::tank_drive)
                        ? MixRole::tank_third
                        : role;
            }
        }
        if (!roles.finish()) {
            return false;
        }
    }
    return archive.good;
}

[[gnu::noinline]] constexpr bool
valid_telemetry_dashboard(const telemetry::DashboardSettings& settings) noexcept {
    bool ended{};
    for (std::size_t i{}; i < settings.pins.size(); ++i) {
        const auto pin = settings.pins[i];
        if (pin == 0) {
            ended = true;
            continue;
        }
        const bool known = telemetry::is_afhds_sensor(pin)
            ? true
            : telemetry::is_crsf_field(pin)
            ? (pin >> 24) == 0 && telemetry::group_type(telemetry::crsf_field_group(pin)) != 0
            : telemetry::is_crsf_group(pin)
            ? (pin & 0xFFC00000U) == telemetry::crsf_group_bit &&
                  telemetry::group_type(pin) != 0
            : ((pin - 1U) >> 12) <= 257U &&
                  telemetry::sensor_quantity(pin) <= telemetry::Quantity::battery_remaining;
        if (ended || !known) {
            return false;
        }
        for (std::size_t j{}; j < i; ++j) {
            if (settings.pins[j] == pin) {
                return false;
            }
        }
    }
    return true;
}

template <typename Archive, typename Snapshot>
constexpr bool transfer_telemetry_dashboard(Archive& archive, Snapshot& settings,
                                            const bool present = true,
                                            const bool store_enabled = true,
                                            const bool legacy_pins = false) noexcept {
    if (!present) {
        if constexpr (!std::is_const_v<Snapshot>) {
            settings = {};
        }
        return true;
    }
    if (store_enabled) {
        auto enabled = settings.enabled;
        archive.field(enabled);
        if constexpr (!std::is_const_v<Snapshot>) {
            settings.enabled = enabled;
        }
    }
    const auto pin_count = legacy_pins ? telemetry::legacy_dashboard_pin_capacity
                                       : telemetry::dashboard_pin_capacity;
    for (auto& pin : std::span{settings.pins}.first(pin_count)) {
        auto lo = static_cast<std::uint16_t>(pin);
        auto hi = static_cast<std::uint8_t>(pin >> 16);
        archive.field(lo);
        archive.field(hi);
        if constexpr (!std::is_const_v<Snapshot>) {
            pin = (std::uint32_t{hi} << 16) | lo;
        }
    }
    if constexpr (std::is_same_v<Archive, Reader>) {
        std::ranges::fill(std::span{settings.pins}.subspan(pin_count), 0);
        if (!valid_telemetry_dashboard(settings)) {
            archive.reject(archive.position - 3 * pin_count);
        }
    } else if (!valid_telemetry_dashboard(settings)) {
        archive.good = false;
    }
    return archive.good;
}

template <typename Archive, typename Snapshot>
constexpr bool transfer_crsf_channel_blocks(Archive& archive, Snapshot& model,
                                            const bool present, const bool top_rssi = false) noexcept {
    if constexpr (firmware::features::x9e) {
        auto blocks = model.crsf_channel_blocks();
        std::uint8_t mask{};
        if constexpr (std::is_const_v<Snapshot>) {
            for (std::size_t link = 0; link < blocks.size(); ++link) {
                mask |= static_cast<std::uint8_t>(blocks[link] << link);
            }
            if (top_rssi) {
                if (model.top_rssi_source() > blocks.size()) return false;
                mask |= static_cast<std::uint8_t>(model.top_rssi_source() << blocks.size());
            }
        }
        if (present) {
            archive.field(mask);
        }
        if constexpr (!std::is_const_v<Snapshot>) {
            const auto source = static_cast<std::uint8_t>(mask >> blocks.size());
            if (source > (top_rssi ? blocks.size() : 0U)) {
                archive.reject(archive.position - 1);
                return false;
            }
            for (std::size_t link = 0; link < blocks.size(); ++link) {
                blocks[link] = (mask & (1U << link)) != 0;
            }
            model.set_top_rssi_source(source);
        }
    }
    return archive.good;
}

template <typename Archive, typename Labels>
constexpr bool transfer_switch_label_entries(Archive& archive, Labels& labels,
                                             const std::size_t count) noexcept {
    if constexpr (std::is_const_v<Labels>) {
        for (std::size_t i{}; i < labels.size(); ++i) {
            if (labels[i] != MultiSwitchLabel{}) {
                archive.field(static_cast<std::uint8_t>(i));
                for (const auto ch : labels[i]) archive.field(static_cast<std::uint8_t>(ch));
            }
        }
    } else {
        std::size_t minimum{};
        for (std::size_t n{}; n < count; ++n) {
            const auto index = archive.byte();
            if (index < minimum || index >= labels.size()) {
                archive.reject(archive.position - 1);
                return false;
            }
            minimum = static_cast<std::size_t>(index) + 1;
            for (auto& ch : labels[index]) {
                const auto byte = archive.byte();
                if (byte != 0 && (byte < ' ' || byte > '~')) {
                    archive.reject(archive.position - 1);
                    return false;
                }
                ch = static_cast<char>(byte);
            }
        }
    }
    return archive.good;
}

template <typename Archive, typename Snapshot>
constexpr bool transfer_switch_labels(Archive& archive, Snapshot& model,
                                      const bool present, const bool position_format) noexcept {
    if constexpr (firmware::features::switch_labels) {
        static_assert(physical_switch_count * SwitchLabels::positions < 255);
        auto& labels = model.switch_labels;
        if constexpr (std::is_const_v<Snapshot>) {
            if (!present) return true;
            const auto count = static_cast<std::size_t>(
                std::ranges::count_if(labels.text, [](const auto& label) { return label != MultiSwitchLabel{}; }));
            const auto positions = position_format
                ? static_cast<std::size_t>(std::ranges::count_if(
                      labels.position_text, [](const auto& label) { return label != MultiSwitchLabel{}; }))
                : 0;
            if (!labels.enabled && count == 0 && positions == 0) return true;
            archive.field(static_cast<std::uint8_t>(count | (labels.enabled ? 0x80U : 0U)));
            if (!transfer_switch_label_entries(archive, labels.text, count)) return false;
            if (positions) {
                archive.field(static_cast<std::uint8_t>(positions));
                return transfer_switch_label_entries(archive, labels.position_text, positions);
            }
        } else {
            labels = {};
            const auto has_data = [&] {
                return archive.good && archive.position < archive.bytes.size() &&
                       archive.bytes[archive.position] != 0xFF;
            };
            if (present && has_data()) {
                const auto header = archive.byte();
                labels.enabled = (header & 0x80U) != 0;
                if (!transfer_switch_label_entries(archive, labels.text, header & 0x7FU)) {
                    return false;
                }
                if (position_format && has_data()) {
                    const auto positions = archive.byte();
                    return transfer_switch_label_entries(archive, labels.position_text, positions);
                }
            }
        }
    }
    return archive.good;
}

// Two explicit wire bytes preserve even a disabled selection, independently of Condition's ABI.
template <typename Archive, typename ModelType>
constexpr bool transfer_elrs_arming(Archive& archive, ModelType& model,
                                     const bool enabled = true) noexcept {
    auto& arming = model.elrs_arming;
    if (!enabled) {
        if constexpr (std::is_const_v<ModelType>) {
            return !arming.switch_mode && !arming.condition.enabled() &&
                   arming.condition.index() == 0 &&
                   arming.condition.position() == SwitchPosition::up &&
                   !arming.condition.inverted();
        } else {
            arming = {};
            return archive.good;
        }
    }
    if constexpr (std::is_const_v<ModelType>) {
        archive.field(static_cast<std::uint8_t>(
            (arming.switch_mode ? 1U : 0U) | (arming.condition.enabled() ? 2U : 0U) |
            (arming.condition.inverted() ? 4U : 0U) |
            (static_cast<unsigned>(static_cast<int>(arming.condition.position()) + 1) << 3)));
        archive.field(arming.condition.index());
    } else {
        const auto flags = archive.byte();
        const auto index = archive.byte();
        if ((flags & 0x80U) != 0 || (flags >> 3) > 8U) {
            archive.reject(archive.position - 2);
            return false;
        }
        arming.switch_mode = (flags & 1U) != 0;
        arming.condition = Condition{(flags & 2U) != 0, index,
            static_cast<SwitchPosition>(static_cast<int>(flags >> 3) - 1), (flags & 4U) != 0};
    }
    return archive.good;
}

template <typename Archive, typename Snapshot>
constexpr bool transfer(Archive& archive, Snapshot& state, const bool sound_options = true,
                        const bool curve_options = true, const bool tank_options = true,
                        const bool third_motor = true, const bool multiswitch_switches = true,
                        const bool multiswitch_layouts = true,
                        const std::uint16_t source_format = format_version) noexcept {
    if constexpr (std::is_const_v<std::remove_reference_t<decltype((state.model))>>) {
        if (source_format < elrs_arming_format && uses_dashboard_switch(state.model)) return false;
    }
    if (!transfer_model_counts(archive, state.model)) {
        return false;
    }
    for (auto& calibration : state.setup.calibration) {
        archive.field(calibration.minimum);
        archive.field(calibration.center);
        archive.field(calibration.maximum);
    }
    for (auto& mapping : state.setup.mapping) {
        archive.field(mapping.physical_index);
        archive.field(mapping.reversed);
    }
    return transfer_model_lines(archive, state.model, false, multiswitch_switches, source_format) &&
           transfer_model_extension(archive, state.model, source_format) &&
           transfer_multiswitch(archive, state.model, false, multiswitch_layouts) &&
           transfer_dashboard_options(archive, state.model, sound_options, false, false, nullptr,
                                      source_format > pre_elrs_bind_format) &&
           transfer_multiswitch_controls(archive, state.model, source_format) &&
           transfer_curves(archive, state.model, curve_options) &&
#ifdef CORETX_LEGACY_RADIO
           transfer_tank(archive, state.model, tank_options, third_motor) &&
#else
           transfer_tank(archive, state.model, tank_options, third_motor, expanded_model(source_format)) &&
#endif
           transfer_telemetry_dashboard(archive, state.model.telemetry_dashboard,
                                        source_format >= telemetry_format_version, true,
                                        source_format == telemetry_format_version) &&
           transfer_crsf_channel_blocks(archive, state.model, source_format >= 21) &&
           transfer_elrs_arming(archive, state.model, source_format >= elrs_arming_format) &&
           transfer_switch_labels(archive, state.model, source_format >= switch_labels_format,
                                  source_format > switch_labels_format);
}

[[nodiscard]] constexpr std::uint32_t crc_byte(std::uint32_t crc,
                                               const std::uint8_t byte) noexcept {
    crc ^= byte;
    for (unsigned bit{0}; bit < 8; ++bit) {
        crc = (crc >> 1) ^ ((crc & 1U) != 0 ? 0xEDB88320U : 0U);
    }
    return crc;
}

[[nodiscard]] constexpr std::uint32_t
record_crc(const std::span<const std::uint8_t>& record) noexcept {
    std::uint32_t crc = 0xFFFFFFFFU;
    for (std::size_t i{0}; i < record.size(); ++i) {
        if ((i < checksum_offset) || (i >= (checksum_offset + 4))) {
            crc = crc_byte(crc, record[i]);
        }
    }
    return ~crc;
}

template <typename Snapshot>
[[nodiscard]] constexpr SlotInfo decode_into(const std::span<const std::uint8_t>& record,
                                             Snapshot& state) noexcept {
    if (record.empty()) {
        return {{Error::empty}, 0};
    }
    if (record.size() != slot_size) {
        return {{Error::truncated}, 0};
    }
    if (std::all_of(record.begin(), record.end(), [](const auto value) { return value == 0xFF; })) {
        return {{Error::empty}, 0};
    }
    Reader header{record.first(header_size)};
    std::uint32_t identifier{};
    std::uint16_t version{};
    std::uint16_t length{};
    std::uint32_t generation{};
    std::uint32_t checksum{};
    header.word(identifier);
    header.field(version);
    header.field(length);
    header.word(generation);
    header.word(checksum);
    if (identifier != magic) {
        return {{Error::magic}, 0};
    }
    if (checksum != record_crc(record)) {
        return {{Error::checksum, checksum_offset}, 0};
    }
    if (version > format_version) {
        return {{Error::version, 4}, 0};
    }
    if (version < oldest_format_version) {
        return {{Error::obsolete, 4}, 0};
    }
#if defined(__arm__) || defined(__thumb__)
    if (version != format_version) {
        return {{Error::version, 4}, 0};
    }
#endif
    if (version > pre_elrs_arming_format && version < elrs_arming_format) {
        return {{Error::version, 4}, 0};
    }
    if ((length > maximum_payload) ||
        !std::all_of(record.begin() + header_size + length, record.end(),
                     [](const auto value) { return value == 0xFF; })) {
        return {{Error::length, 6}, 0};
    }
    Reader payload{record.subspan(header_size, length)};
    if (!transfer(payload, state, version >= 7, version >= 8, version >= 9, version >= 10,
                  version >= 11, version >= 12, version)) {
        return {{Error::field, header_size + payload.error_offset}, 0};
    }
    if (payload.position != length) {
        return {{Error::length, 6}, 0};
    }
    if (version < elrs_arming_format && uses_dashboard_switch(state.model)) {
        return {{Error::model, 4}, 0};
    }
    return {validate(state.model, state.setup), generation};
}

} // namespace detail

constexpr Status validate(const Model& model, const ControlSetup& setup) noexcept {
    if (const auto status = coretx::validate(model); !status) {
        return {status.code == ErrorCode::tank_unavailable ? Error::module_unavailable
                                                           : Error::model};
    }
    if (!coretx::validate(setup)) {
        return {Error::setup};
    }
    return {};
}

constexpr Status validate(const State& state) noexcept {
    return validate(state.model, state.setup);
}

constexpr std::uint32_t crc32(const std::span<const std::uint8_t>& data) noexcept {
    std::uint32_t crc = 0xFFFFFFFFU;
    for (const auto byte : data) {
        crc = detail::crc_byte(crc, byte);
    }
    return ~crc;
}

constexpr Status encode(const Model& model, const ControlSetup& setup,
                        const std::uint32_t generation, Record& record) noexcept {
    if (const auto status = validate(model, setup); !status) {
        return status;
    }
    record.fill(0xFF);
    detail::Writer payload{std::span{record}.subspan(header_size)};
    const detail::StateView<const Model, const ControlSetup> state{model, setup};
    if (!detail::transfer(payload, state)) {
        return {Error::length};
    }
    detail::Writer header{std::span{record}.first(header_size)};
    header.word(detail::magic);
    header.field(format_version);
    header.field(static_cast<std::uint16_t>(payload.position));
    header.word(generation);
    header.word(0);
    detail::Writer checksum{std::span{record}.subspan(detail::checksum_offset, 4)};
    checksum.word(detail::record_crc(record));
    return {};
}

constexpr Status encode(const State& state, const std::uint32_t generation,
                        Record& record) noexcept {
    return encode(state.model, state.setup, generation, record);
}

constexpr SlotInfo decode_parts(const std::span<const std::uint8_t>& record, Model& model,
                                ControlSetup& setup) noexcept {
    detail::StateView<Model, ControlSetup> state{model, setup};
    return detail::decode_into(record, state);
}

constexpr SlotInfo decode(const std::span<const std::uint8_t>& record, State& state) noexcept {
    State candidate{};
    const auto info = detail::decode_into(record, candidate);
    if (info) {
        state = candidate;
    }
    return info;
}

constexpr SlotInfo inspect(const std::span<const std::uint8_t>& record) noexcept {
    State candidate{};
    return detail::decode_into(record, candidate);
}

constexpr Selection select_slots(const SlotInfo a, const SlotInfo b,
                                 const bool identical) noexcept {
    Selection result{{}, {a.status, b.status}, 0, a.generation};
    // Never overwrite an intact record from a newer, unsupported format.
    if ((a.status.code == Error::version) || (b.status.code == Error::version)) {
        result.status = {Error::version};
    } else if ((a.status.code == Error::module_unavailable) ||
               (b.status.code == Error::module_unavailable)) {
        result.status = {Error::module_unavailable};
    } else if (!a && !b) {
        result.status = {(a.status.code == Error::empty) && (b.status.code == Error::empty)
                             ? Error::empty
                             : Error::no_valid_slot};
    } else if (!a) {
        result.slot = 1;
        result.generation = b.generation;
    } else if (b) {
        const std::uint32_t distance = b.generation - a.generation;
        if ((distance == 0x80000000U) || ((distance == 0) && !identical)) {
            result.status = {Error::generation};
        } else if ((distance != 0) && (distance < 0x80000000U)) {
            result.slot = 1;
            result.generation = b.generation;
        }
    }
    return result;
}

constexpr Selection select(const std::span<const std::uint8_t>& first,
                           const std::span<const std::uint8_t>& second) noexcept {
    const auto a = inspect(first);
    const auto b = inspect(second);
    return select_slots(a, b, std::equal(first.begin(), first.end(), second.begin(), second.end()));
}

constexpr Selection select_into(const std::span<const std::uint8_t>& first,
                                const std::span<const std::uint8_t>& second,
                                State& scratch) noexcept {
    const auto a = detail::decode_into(first, scratch);
    const auto b = detail::decode_into(second, scratch);
    auto result =
        select_slots(a, b, std::equal(first.begin(), first.end(), second.begin(), second.end()));
    if (result && (result.slot == 0)) {
        result.status = detail::decode_into(first, scratch).status;
    }
    return result;
}

constexpr const char* error_message(const Error& error) noexcept {
    switch (error) {
    case Error::none:
        return "no error";
    case Error::empty:
        return "no stored state";
    case Error::truncated:
        return "incomplete slot";
    case Error::magic:
        return "invalid storage identifier";
    case Error::version:
        return "unsupported storage version";
    case Error::obsolete:
        return "obsolete storage version";
    case Error::length:
        return "invalid payload length or reserved bytes";
    case Error::checksum:
        return "CRC mismatch";
    case Error::field:
        return "invalid serialized field";
    case Error::model:
        return "invalid stored model";
    case Error::setup:
        return "invalid stored calibration or mapping";
    case Error::no_valid_slot:
        return "neither storage slot is valid";
    case Error::generation:
        return "ambiguous storage generations";
    case Error::module_unavailable:
        return "model requires tank mixer module";
    }
    return "unknown storage error";
}

} // namespace coretx::storage
