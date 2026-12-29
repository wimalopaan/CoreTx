// SPDX-License-Identifier: GPL-2.0-or-later
// RC arithmetic derived from EdgeTX, radio/src/mixer.cpp and edgetx_helpers.h.
#pragma once

#include <string_view>

#include "coretx/radio/telemetry.hpp"

#include "coretx/core/mix_value.hpp"
#include "coretx/features.hpp"
#include "coretx/utility/bounded_value.hpp"
#include "coretx/utility/fixed_bitset.hpp"
#include "coretx/utility/fixed_vector.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <type_traits>
#include <utility>

namespace coretx {

inline constexpr std::int16_t resolution = 1024;
inline constexpr std::size_t analog_count = 22;
inline constexpr std::size_t auxiliary_count = firmware::features::x9e ? 12 : 11;
inline constexpr auto auxiliary_analog_indices = [] {
    std::array<std::size_t, auxiliary_count> indices{6, 7, 8, 9, 4, 5, 10, 11, 12, 13, 14};
    if constexpr (firmware::features::x9e) {
        indices.back() = 15;
    }
    return indices;
}();
inline constexpr std::uint32_t all_analogs = (std::uint32_t{1} << analog_count) - 1U;
inline constexpr std::size_t trim_count = 4;
inline constexpr std::size_t legacy_physical_switch_count = 16;
inline constexpr std::size_t physical_switch_count =
    firmware::features::x9e ? 26 : legacy_physical_switch_count;
inline constexpr std::size_t switch_count = physical_switch_count + trim_count;
inline constexpr std::size_t input_count = firmware::features::x9e ? 64 : 8;
inline constexpr std::size_t channel_count = firmware::features::x9e ? 32 : 16;
inline constexpr std::size_t max_input_lines =
    (firmware::features::t12 || firmware::features::x9e) ? 64 : 16;
inline constexpr std::size_t max_mix_lines =
    (firmware::features::t12 || firmware::features::x9e) ? 64 : 24;
inline constexpr std::size_t legacy_logical_switch_count = 8;
inline constexpr std::size_t logical_switch_count =
    (firmware::features::t12 || firmware::features::x9e) ? 64 : legacy_logical_switch_count;
using LogicalMask = std::conditional_t<logical_switch_count == 64, std::uint64_t, std::uint8_t>;
[[nodiscard]] constexpr LogicalMask logical_bit(const std::size_t index) noexcept {
    return static_cast<LogicalMask>(LogicalMask{1} << index);
}
// MultiSwitch button states M11..M48 follow the logical switches.
inline constexpr std::size_t multiswitch_switch_count = 32;
inline constexpr std::size_t multiswitch_switch_base = switch_count + logical_switch_count;
inline constexpr std::size_t condition_count = multiswitch_switch_base + multiswitch_switch_count;
// Stable across hardware profiles and outside all physical, logical and MultiSwitch ranges.
inline constexpr std::uint8_t dashboard_switch_index = 126;
static_assert(condition_count <= dashboard_switch_index);
inline constexpr std::size_t curve_count = 4;

[[nodiscard]] constexpr bool logical_index(const std::size_t index) noexcept {
    return (index >= switch_count) && (index < multiswitch_switch_base);
}
[[nodiscard]] constexpr bool multiswitch_index(const std::size_t index) noexcept {
    return (index >= multiswitch_switch_base) && (index < condition_count);
}

struct Curve {
    // The outer x coordinates are fixed at -100 and +100 percent.
    std::array<std::int8_t, 3> x{-50, 0, 50};
    std::array<std::int8_t, 5> y{-100, -50, 0, 50, 100};
    constexpr bool operator==(const Curve&) const noexcept = default;
};

struct InputWeightTag;
struct MixWeightTag;
struct InputOffsetTag;
struct MixOffsetTag;
struct ExpoPercentTag;
struct TravelPermilleTag;
struct SubtrimPermilleTag;
struct TrimStepsTag;

using InputWeight = BoundedValue<InputWeightTag, std::int8_t, -100, 100>;
using MixWeight = BoundedValue<MixWeightTag, std::int16_t, -500, 500>;
using InputOffset = BoundedValue<InputOffsetTag, std::int8_t, -100, 100>;
using MixOffset = BoundedValue<MixOffsetTag, std::int16_t, -500, 500>;
using ExpoPercent = BoundedValue<ExpoPercentTag, std::int8_t, -100, 100>;
using TravelPermille = BoundedValue<TravelPermilleTag, std::int16_t, -1500, 1500>;
using SubtrimPermille = BoundedValue<SubtrimPermilleTag, std::int16_t, -1000, 1000>;
using TrimSteps = BoundedValue<TrimStepsTag, std::int8_t, -127, 127>;

static_assert(sizeof(InputWeight) == sizeof(std::int8_t));
static_assert(sizeof(MixWeight) == sizeof(std::int16_t));
static_assert(sizeof(InputOffset) == sizeof(std::int8_t));
static_assert(sizeof(MixOffset) == sizeof(std::int16_t));
static_assert(sizeof(ExpoPercent) == sizeof(std::int8_t));
static_assert(sizeof(TravelPermille) == sizeof(std::int16_t));
static_assert(sizeof(SubtrimPermille) == sizeof(std::int16_t));
static_assert(sizeof(TrimSteps) == sizeof(std::int8_t));

enum class SourceKind : std::uint8_t { analog, input, switch_position, maximum };

struct Source {
    SourceKind kind{SourceKind::analog};
    // Switch positions use condition indices: physical switches/trim rockers and M11..M48.
    std::uint8_t index{};
    bool inverted{};
};

// Stored analog/switch IDs keep their physical binding after an input-mode change.
[[nodiscard]] constexpr Source resolve_source(Source source, const std::uint32_t analogs,
                                              const std::uint32_t switches) noexcept {
    if (source.kind == SourceKind::analog && source.index < analog_count &&
        (analogs & (1U << source.index)) == 0) {
        for (std::size_t i{0}; i < auxiliary_count; ++i) {
            if (source.index == auxiliary_analog_indices[i] && (switches & (1U << i)) != 0) {
                source.kind = SourceKind::switch_position;
                source.index = static_cast<std::uint8_t>(i);
                break;
            }
        }
    } else if (source.kind == SourceKind::switch_position && source.index < auxiliary_count &&
               (switches & (1U << source.index)) == 0 &&
               (analogs & (1U << auxiliary_analog_indices[source.index])) != 0) {
        source.index = static_cast<std::uint8_t>(auxiliary_analog_indices[source.index]);
        source.kind = SourceKind::analog;
    }
    return source;
}

[[nodiscard]] constexpr Source comparison_source(const std::size_t index) noexcept {
    return {index < analog_count ? SourceKind::analog : SourceKind::switch_position,
            static_cast<std::uint8_t>(index < analog_count ? index : index - analog_count)};
}

[[nodiscard]] constexpr std::uint8_t comparison_source_index(const Source source) noexcept {
    return static_cast<std::uint8_t>(source.index +
                                     (source.kind == SourceKind::analog ? 0 : analog_count));
}

[[nodiscard]] constexpr std::uint32_t condition_switch_mask(const std::uint32_t analogs,
                                                            std::uint32_t switches) noexcept {
    for (std::size_t i{0}; i < auxiliary_count; ++i) {
        if ((analogs & (1U << auxiliary_analog_indices[i])) != 0) {
            switches |= 1U << i;
        }
    }
    return switches;
}

enum class SwitchPosition : std::int8_t {
    up = -1,
    middle = 0,
    down = 1,
    pos1 = 2,
    pos2,
    pos3,
    pos4,
    pos5,
    pos6
};

[[nodiscard]] constexpr bool valid_switch_position(const SwitchPosition position) noexcept {
    return (position >= SwitchPosition::up) && (position <= SwitchPosition::pos6);
}

[[nodiscard]] constexpr std::int16_t switch_value(const SwitchPosition position) noexcept {
    if (position <= SwitchPosition::down) {
        return static_cast<std::int16_t>(std::to_underlying(position) * resolution);
    }
    constexpr std::array<std::int16_t, 6> values{-1024, -614, -205, 205, 614, 1024};
    return valid_switch_position(position) ? values[static_cast<std::size_t>(position) - 2] : 0;
}

class Condition {
  public:
    constexpr Condition() noexcept = default;
    constexpr Condition(const bool enabled, const std::uint8_t index = 0,
                        const SwitchPosition position = SwitchPosition::up,
                        const bool inverted = false) noexcept
        : index_(index),
          flags_(static_cast<std::uint8_t>(position_code(position) | (enabled ? enabled_mask : 0U) |
                                           (inverted ? inverted_mask : 0U))) {}

    [[nodiscard]] constexpr bool enabled() const noexcept { return (flags_ & enabled_mask) != 0; }
    // Physical switches, trim rockers, logical switches, then M11..M48.
    [[nodiscard]] constexpr std::uint8_t index() const noexcept { return index_; }
    [[nodiscard]] constexpr SwitchPosition position() const noexcept {
        return static_cast<SwitchPosition>(static_cast<int>(flags_ & position_mask) - 1);
    }
    [[nodiscard]] constexpr bool inverted() const noexcept { return (flags_ & inverted_mask) != 0; }
    constexpr void set_enabled(const bool value) noexcept { set_flag(enabled_mask, value); }
    constexpr void set_index(const std::uint8_t value) noexcept { index_ = value; }
    constexpr void set_position(const SwitchPosition value) noexcept {
        flags_ = static_cast<std::uint8_t>((flags_ & ~position_mask) | position_code(value));
    }
    constexpr void set_inverted(const bool value) noexcept { set_flag(inverted_mask, value); }

  private:
    inline static constexpr std::uint8_t position_mask = 0x0F;
    inline static constexpr std::uint8_t enabled_mask = 0x10;
    inline static constexpr std::uint8_t inverted_mask = 0x20;

    [[nodiscard]] static constexpr std::uint8_t position_code(const SwitchPosition value) noexcept {
        // Invalid positions must remain invalid rather than wrap into a valid nibble.
        return valid_switch_position(value) ? static_cast<std::uint8_t>(static_cast<int>(value) + 1)
                                            : position_mask;
    }
    constexpr void set_flag(const std::uint8_t mask, const bool value) noexcept {
        flags_ = static_cast<std::uint8_t>((flags_ & ~mask) | (value ? mask : 0U));
    }

    std::uint8_t index_{};
    std::uint8_t flags_{};
};

static_assert(sizeof(Condition) == 2);

struct ElrsArming {
    bool switch_mode{};
    Condition condition{};
};

enum class LogicalFunction : std::uint8_t {
    disabled,
    greater,
    less,
    equal,
    not_equal,
    greater_equal,
    less_equal,
    and_,
    or_,
    xor_,
    srff
};

struct LogicalSwitch {
    LogicalFunction function{};
    // Comparisons: analogs followed by physical switches/trim rockers.
    // Boolean functions: condition indices (switches, trim rockers, logical switches, M11..M48).
    std::uint8_t a{};
    std::uint8_t b{};
    SwitchPosition position_a{SwitchPosition::up};
    SwitchPosition position_b{SwitchPosition::up};
    bool inverted_a{};
    bool inverted_b{};
    bool inverted{};
    std::int16_t threshold{};
};

struct LogicalState {
    std::array<std::int16_t, input_count> inputs{};
    // Zero means no trim; the magnitude is the one-based stick and the sign its direction.
    std::array<std::int8_t, input_count> input_trims{};
    LogicalMask latches{};
    [[no_unique_address]]
    std::conditional_t<firmware::features::tankmix, bool, firmware::DisabledFeature> tank_reverse{};
};

struct LogicalFrame {
    LogicalMask available{};
    LogicalMask active{};
};

enum class InputSide : std::uint8_t { both, negative, positive };
enum class TrimSource : std::uint8_t { automatic, none, stick1, stick2, stick3, stick4 };
enum class Multiplex : std::uint8_t { add, multiply, replace };
enum class MixRole : std::uint8_t { manual, tank_drive, tank_forward, tank_reverse, tank_third };

struct TankMixer {
    // Retain storage metadata in module-free builds for lossless inactive-model roundtrips.
    bool enabled{};
    std::uint8_t drive_input{0}, steering_input{1}, left_channel{0}, right_channel{1},
        steering_percent{100}, hysteresis_percent{3};
    bool reverse_steering{true};
    bool third_motor{};
    std::uint8_t third_channel{2};
    // Assigned on first use; retained with the editable model curve while disabled.
    std::uint8_t third_curve{};
    constexpr bool operator==(const TankMixer&) const noexcept = default;
};

struct InputLine {
    std::uint8_t destination{};
    Source source{};
    Condition condition{};
    InputSide side{InputSide::both};
    TrimSource trim{TrimSource::automatic};
    InputWeight weight_percent{InputWeight::constant<100>()};
    InputOffset offset_percent{};
    ExpoPercent expo_percent{};
    // 0 disables the curve; 1..4 select a model curve.
    std::uint8_t curve{};
};

struct MixLine {
    std::uint8_t destination{};
    Source source{SourceKind::input, 0, false};
    Condition condition{};
    Multiplex multiplex{Multiplex::add};
    bool carry_trim{true};
    MixWeight weight_percent{MixWeight::constant<100>()};
    MixOffset offset_percent{};
    std::uint8_t curve{};
    MixRole role{MixRole::manual};
};

struct Output {
    TravelPermille minimum_permille{TravelPermille::constant<-1000>()};
    TravelPermille maximum_permille{TravelPermille::constant<1000>()};
    SubtrimPermille subtrim_permille{};
    bool reversed{};
};

inline constexpr std::size_t output_name_length = 6;
using OutputName = std::array<char, output_name_length>;
inline constexpr std::string_view output_name_characters =
    " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

[[nodiscard]] constexpr std::string_view output_name_text(const OutputName& name) noexcept {
    auto size = name.size();
    while (size && (name[size - 1] == '\0' || name[size - 1] == ' ')) --size;
    return {name.data(), size};
}

[[nodiscard]] constexpr bool has_output_names(const auto& model) noexcept {
    for (const auto& name : model.output_names) {
        if (!output_name_text(name).empty()) return true;
    }
    return false;
}

inline constexpr std::size_t multiswitch_function_count = 8;
inline constexpr std::size_t multiswitch_label_length = 6;
using MultiSwitchLabel = std::array<char, multiswitch_label_length>;
struct SwitchLabels {
    static constexpr auto positions = static_cast<std::size_t>(SwitchPosition::pos6) + 2;
    [[nodiscard]] static constexpr std::size_t key(const std::size_t input,
                                                    const SwitchPosition position) noexcept {
        return input * positions + static_cast<std::size_t>(static_cast<int>(position) + 1);
    }

    // Older records label a switch rather than individual positions.
    std::array<MultiSwitchLabel, physical_switch_count> text{};
    std::array<MultiSwitchLabel, physical_switch_count * positions> position_text{};
    bool enabled{};
    [[nodiscard]] constexpr bool used() const noexcept {
        if (enabled) return true;
        for (const auto& label : text) {
            if (label != MultiSwitchLabel{}) return true;
        }
        for (const auto& label : position_text) {
            if (label != MultiSwitchLabel{}) return true;
        }
        return false;
    }
};

namespace multiswitch_control {
inline constexpr unsigned byte_bits = std::numeric_limits<std::uint8_t>::digits;
inline constexpr unsigned source_bits = 5;
inline constexpr unsigned position_bits = 4;
inline constexpr unsigned output_bits = 3;
inline constexpr unsigned position_shift = source_bits;
inline constexpr unsigned output_shift = position_shift + position_bits;
inline constexpr std::uint16_t source_mask = (1U << source_bits) - 1U;
inline constexpr std::uint16_t condition_mask = (1U << (source_bits + position_bits)) - 1U;
inline constexpr std::uint16_t no_source = firmware::features::x9e ? condition_mask : source_mask;
inline constexpr std::uint16_t position_mask = ((1U << position_bits) - 1U) << position_shift;
inline constexpr std::uint16_t output_mask = ((1U << output_bits) - 1U) << output_shift;
inline constexpr std::uint16_t address_override = 1U << (output_shift + output_bits);
inline constexpr std::uint16_t inverted = address_override << 1;
inline constexpr std::uint16_t valid_mask = (inverted << 1) - 1U;
} // namespace multiswitch_control

struct MultiSwitchControl {
    std::array<std::uint8_t, sizeof(std::uint16_t) + sizeof(std::uint8_t)> bytes{
        static_cast<std::uint8_t>(multiswitch_control::no_source & 0xFFU),
        static_cast<std::uint8_t>(multiswitch_control::no_source >> 8U), 0};

    [[nodiscard]] constexpr std::uint16_t flags() const noexcept {
        return static_cast<std::uint16_t>(
            bytes[0] | (std::uint16_t{bytes[1]} << multiswitch_control::byte_bits));
    }
    [[nodiscard]] constexpr std::uint8_t output() const noexcept {
        return static_cast<std::uint8_t>((flags() & multiswitch_control::output_mask) >>
                                         multiswitch_control::output_shift);
    }
    constexpr bool set_output(const std::uint8_t value) noexcept {
        if (value >= multiswitch_function_count) {
            return false;
        }
        set_flags(static_cast<std::uint16_t>(
            (flags() & ~multiswitch_control::output_mask) |
            (std::uint16_t{value} << multiswitch_control::output_shift)));
        return true;
    }
    [[nodiscard]] constexpr std::int16_t address() const noexcept {
        return (flags() & multiswitch_control::address_override) != 0 ? bytes.back() : -1;
    }
    constexpr bool set_address(const int value) noexcept {
        if ((value < -1) || (value > std::numeric_limits<std::uint8_t>::max())) {
            return false;
        }
        bytes.back() = static_cast<std::uint8_t>(value < 0 ? 0 : value);
        set_flags(static_cast<std::uint16_t>(
            (std::uint32_t{flags()} & ~std::uint32_t{multiswitch_control::address_override}) |
            (value < 0 ? 0U : multiswitch_control::address_override)));
        return true;
    }
    [[nodiscard]] constexpr std::int16_t target_address(const std::int16_t page) const noexcept {
        return address() < 0 ? page : address();
    }
    [[nodiscard]] constexpr Condition condition() const noexcept {
        if constexpr (firmware::features::x9e) {
            // Nine codes per source; the last nine codes retain the position of an inactive condition.
            const auto code = flags() & multiswitch_control::condition_mask;
            const bool enabled = code < multiswitch_control::no_source - 8;
            return {enabled, static_cast<std::uint8_t>(enabled ? code / 9 : 0),
                    static_cast<SwitchPosition>((enabled ? code % 9
                                                        : multiswitch_control::no_source - code) - 1),
                    (flags() & multiswitch_control::inverted) != 0};
        }
        const auto source = static_cast<std::uint8_t>(flags() & multiswitch_control::source_mask);
        const auto position = static_cast<int>((flags() & multiswitch_control::position_mask) >>
                                               multiswitch_control::position_shift);
        return {source != multiswitch_control::no_source,
                static_cast<std::uint8_t>(source == multiswitch_control::no_source ? 0 : source),
                static_cast<SwitchPosition>(position - 1),
                (flags() & multiswitch_control::inverted) != 0};
    }
    constexpr bool set_condition(const Condition& value) noexcept {
        if (!valid_switch_position(value.position()) ||
            (value.enabled() &&
             ((value.index() >= (switch_count + legacy_logical_switch_count)) ||
              ((value.index() >= switch_count) && (value.position() != SwitchPosition::up) &&
               (value.position() != SwitchPosition::down))))) {
            return false;
        }
        const auto position = static_cast<unsigned>(static_cast<int>(value.position()) + 1);
        const auto code = firmware::features::x9e
                              ? (value.enabled() ? value.index() * 9U + position
                                                 : multiswitch_control::no_source - position)
                              : (value.enabled() ? value.index() : multiswitch_control::no_source) |
                                    (position << multiswitch_control::position_shift);
        set_flags(static_cast<std::uint16_t>(
            (std::uint32_t{flags()} &
             ~std::uint32_t{multiswitch_control::condition_mask | multiswitch_control::inverted}) |
            code |
            (value.inverted() ? multiswitch_control::inverted : 0U)));
        return true;
    }
    constexpr bool operator==(const MultiSwitchControl&) const noexcept = default;

  private:
    constexpr void set_flags(const std::uint16_t value) noexcept {
        bytes[0] = static_cast<std::uint8_t>(value);
        bytes[1] = static_cast<std::uint8_t>(value >> multiswitch_control::byte_bits);
    }
};

enum class MultiSwitchLayout : std::uint8_t { rows2_columns4, rows2_columns2, rows1_columns2 };

[[nodiscard]] constexpr std::size_t multiswitch_buttons(const MultiSwitchLayout layout) noexcept {
    return layout == MultiSwitchLayout::rows2_columns4   ? 8
           : layout == MultiSwitchLayout::rows2_columns2 ? 4
                                                         : 2;
}

struct MultiSwitchPage {
    // -1 disables a page; 0..255 address the SET4 module.
    std::int16_t address{-1};
    std::uint8_t momentary{};
    MultiSwitchLayout layout{MultiSwitchLayout::rows2_columns4};
    std::array<MultiSwitchLabel, multiswitch_function_count> labels{};
    std::array<MultiSwitchControl, multiswitch_function_count> controls{};
    constexpr MultiSwitchPage() noexcept {
        for (std::size_t i{0}; i < controls.size(); ++i) {
            controls[i].set_output(static_cast<std::uint8_t>(i));
        }
    }
    constexpr bool operator==(const MultiSwitchPage&) const noexcept = default;
};
inline constexpr std::size_t multiswitch_page_count = 4;
static_assert(multiswitch_page_count * multiswitch_function_count == multiswitch_switch_count);

enum class RxVoltageSource : std::uint8_t { automatic, battery, cells_sum, cells_minimum };
struct RxVoltageSelection {
    RxVoltageSource source{};
    std::uint8_t instance{};
    constexpr bool operator==(const RxVoltageSelection&) const noexcept = default;
};
inline constexpr std::size_t auxiliary_rx_voltage_count = firmware::features::x9e ? 2 : 0;
inline constexpr std::size_t crsf_channel_block_link_count = firmware::features::x9e ? 3 : 0;
[[nodiscard]] constexpr bool valid_rx_voltage(const RxVoltageSource source,
                                               const std::uint8_t instance) noexcept {
    return source == RxVoltageSource::automatic ? instance == 0
           : source == RxVoltageSource::battery ? true
           : source <= RxVoltageSource::cells_minimum && instance < 128;
}

struct Model {
    // Active lines must be grouped in ascending destination order.
    FixedVector<InputLine, max_input_lines> inputs{};
    FixedVector<MixLine, max_mix_lines> mixes{};
    // Explicit elements avoid partial runtime aggregate initialization with GCC 16.
    std::array<Output, channel_count> outputs{
        Output{}, Output{}, Output{}, Output{}, Output{}, Output{}, Output{}, Output{},
        Output{}, Output{}, Output{}, Output{}, Output{}, Output{}, Output{}, Output{}};
#if CORETX_HAS_OUTPUT_NAMES
    std::array<OutputName, channel_count> output_names{};
#else
    inline static constexpr std::array<OutputName, 0> output_names{};
#endif
    std::array<LogicalSwitch, logical_switch_count> logical_switches{};
    // Explicit elements avoid partial runtime aggregate initialization with GCC 16.
    std::array<Curve, curve_count> curves{Curve{}, Curve{}, Curve{}, Curve{}};
    // 0 disables a slot; the other values are one-based output channels.
    std::array<std::uint8_t, firmware::features::x9e ? 16 : 8> dashboard_channels = [] {
        std::array<std::uint8_t, firmware::features::x9e ? 16 : 8> channels{};
        for (std::size_t i = 0; i < channels.size(); ++i) {
            channels[i] = static_cast<std::uint8_t>(i + 1U);
        }
        return channels;
    }();
    std::array<MultiSwitchPage, multiswitch_page_count> multiswitch{};
    bool crsf_dashboard : 1 {};
    bool elrs_bind_dashboard : 1 {};
    ElrsArming elrs_arming{};
    telemetry::DashboardSettings telemetry_dashboard{};
    [[no_unique_address]] std::conditional_t<firmware::features::switch_labels, SwitchLabels,
                                             firmware::DisabledFeature> switch_labels{};
    [[nodiscard]] constexpr bool switch_labels_enabled(this const auto& self) noexcept {
        if constexpr (firmware::features::switch_labels) return self.switch_labels.enabled;
        return false;
    }
    [[nodiscard]] constexpr auto& switch_label_settings(this auto& self) noexcept {
        return self.switch_labels;
    }
    [[nodiscard]] constexpr bool has_switch_label_settings(this const auto& self) noexcept {
        if constexpr (firmware::features::switch_labels) return self.switch_labels.used();
        return false;
    }
    bool multiswitch_beep : 1 {true};
    RxVoltageSource rx_voltage_source{RxVoltageSource::automatic};
    std::uint8_t rx_voltage_instance{};
    std::array<TrimSteps, trim_count> trims{};
    std::uint8_t trim_switches{};
    TankMixer tank{};
#if CORETX_HAS_OUTPUT_NAMES
    bool output_dashboard{};
#endif
    [[nodiscard]] constexpr bool output_dashboard_enabled(this const auto& self) noexcept {
        if constexpr (firmware::features::output_names) return self.output_dashboard;
        return false;
    }
    constexpr void set_output_dashboard_enabled(this auto& self, const bool enabled) noexcept {
        if constexpr (firmware::features::output_names) self.output_dashboard = enabled;
    }
    constexpr void set_output_name(this auto& self, const std::size_t channel,
                                   const OutputName& name) noexcept {
        if constexpr (firmware::features::output_names) self.output_names[channel] = name;
    }
    constexpr void clear_output_names(this auto& self) noexcept {
        if constexpr (firmware::features::output_names) self.output_names = {};
    }
    [[no_unique_address]] std::conditional_t<firmware::features::x9e,
        std::array<RxVoltageSelection, auxiliary_rx_voltage_count>, firmware::DisabledFeature>
        auxiliary_rx_voltage_storage{};
#if defined(CORETX_X9E) && CORETX_X9E
    std::array<bool, crsf_channel_block_link_count> crsf_upper_blocks{};
    std::uint8_t top_rssi_link{};
#endif

    [[nodiscard]] constexpr std::uint8_t top_rssi_source(this const auto& self) noexcept {
        if constexpr (firmware::features::x9e) return self.top_rssi_link;
        return 0;
    }

    constexpr void set_top_rssi_source(this auto& self, const std::uint8_t source) noexcept {
        if constexpr (firmware::features::x9e) self.top_rssi_link = source;
    }

    [[nodiscard]] constexpr auto crsf_channel_blocks(this auto& self) noexcept {
        using Element = std::conditional_t<std::is_const_v<std::remove_reference_t<decltype(self)>>,
                                           const bool, bool>;
        if constexpr (firmware::features::x9e) {
            return std::span<Element>{self.crsf_upper_blocks};
        } else {
            return std::span<Element>{};
        }
    }

    [[nodiscard]] constexpr auto auxiliary_rx_voltage(this auto& self) noexcept {
        using Element = std::conditional_t<std::is_const_v<std::remove_reference_t<decltype(self)>>,
                                           const RxVoltageSelection, RxVoltageSelection>;
        if constexpr (firmware::features::x9e) {
            return std::span<Element>{self.auxiliary_rx_voltage_storage};
        } else {
            return std::span<Element>{};
        }
    }

    [[nodiscard]] constexpr RxVoltageSelection rx_voltage(const std::size_t link) const noexcept {
        const auto auxiliary = auxiliary_rx_voltage();
        if (link > 0 && link <= auxiliary.size()) {
            return auxiliary[link - 1];
        }
        return {rx_voltage_source, rx_voltage_instance};
    }

    constexpr void set_rx_voltage(const std::size_t link, const RxVoltageSelection value) noexcept {
        const auto auxiliary = auxiliary_rx_voltage();
        if (link > 0 && link <= auxiliary.size()) {
            auxiliary[link - 1] = value;
            return;
        }
        rx_voltage_source = value.source;
        rx_voltage_instance = value.instance;
    }
};

[[nodiscard]] constexpr bool uses_dashboard_switch(const Model& model) noexcept {
    if (model.elrs_arming.condition.index() == dashboard_switch_index) return true;
    for (const auto& line : model.inputs) {
        if ((line.source.kind == SourceKind::switch_position && line.source.index == dashboard_switch_index) ||
            line.condition.index() == dashboard_switch_index) return true;
    }
    for (const auto& line : model.mixes) {
        if ((line.source.kind == SourceKind::switch_position && line.source.index == dashboard_switch_index) ||
            line.condition.index() == dashboard_switch_index) return true;
    }
    for (const auto& line : model.logical_switches) {
        if (line.a == dashboard_switch_index || line.b == dashboard_switch_index) return true;
    }
    return false;
}

struct Controls {
    // Already calibrated and mapped to logical stick order, nominal +/-1024.
    std::array<std::int16_t, analog_count> analogs{};
    std::array<SwitchPosition, switch_count> switches{};
    // Reduced symmetric trim range; one step is two channel units.
    std::array<TrimSteps, trim_count> trims{};
    std::uint32_t active_analogs{all_analogs};
    std::uint32_t active_switches{(1U << switch_count) - 1U};
    // Bit 8 * page + button; unavailable MultiSwitch states never match.
    std::uint32_t multiswitch{};
    std::uint32_t multiswitch_available{};
    bool dashboard_active{};
};

struct Frame {
    std::array<std::int16_t, input_count> inputs{};
    std::array<std::int8_t, input_count> input_trims{};
    std::array<MixValue, channel_count> mixes{};
    std::array<std::int16_t, channel_count> channels{};
    LogicalFrame logical{};
    FixedBitset<max_input_lines> active_input_lines{};
    FixedBitset<max_mix_lines> active_mix_lines{};
    [[no_unique_address]]
    std::conditional_t<firmware::features::tankmix, bool, firmware::DisabledFeature> tank_reverse{};
};

template <typename State> [[nodiscard]] constexpr bool tank_reversed(const State& state) noexcept {
    if constexpr (firmware::features::tankmix) {
        return state.tank_reverse;
    } else {
        return false;
    }
}

enum class ErrorCode : std::uint8_t {
    none,
    line_count,
    destination,
    line_order,
    source,
    condition,
    input_settings,
    mix_settings,
    output_settings,
    control_value,
    arithmetic_overflow,
    logical_settings,
    logical_cycle,
    dashboard_settings,
    multiswitch_settings,
    multiswitch_duplicate,
    curve_settings,
    tank_settings,
    tank_conflict,
    capacity,
    tank_unavailable,
    curve_capacity
};

enum class Stage : std::uint8_t { model, inputs, mixes, outputs, controls };

struct Status {
    ErrorCode code{ErrorCode::none};
    Stage stage{Stage::model};
    std::size_t index{};

    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return code == ErrorCode::none;
    }
};

struct Evaluation {
    Status status{};
    Frame frame{};

    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return static_cast<bool>(status);
    }
};

[[nodiscard]] constexpr Status validate(const Model& model) noexcept;
// Atomically replaces only module-owned lines; manual lines on enabled tank outputs conflict.
[[nodiscard]] constexpr Status configure_tank(Model& model, const TankMixer& tank) noexcept;
[[nodiscard]] constexpr bool tank_mix_active(MixRole role, const Frame& frame) noexcept;
// Percent coordinates are rounded to resolution units; values outside the endpoints saturate.
[[nodiscard]] constexpr std::int32_t evaluate_curve(const Curve& curve,
                                                    std::int32_t input) noexcept;
// No output frame may be published unless status reports success.
[[nodiscard]] constexpr Evaluation evaluate(const Model& model, const Controls& controls) noexcept;
[[nodiscard]] constexpr Evaluation evaluate(const Model& model, const Controls& controls,
                                            LogicalState& state) noexcept;
[[nodiscard]] constexpr const char* error_message(const ErrorCode& code) noexcept;
[[nodiscard]] constexpr const char* stage_name(const Stage& stage) noexcept;

} // namespace coretx

#include "coretx/core/detail/core_impl.hpp"
