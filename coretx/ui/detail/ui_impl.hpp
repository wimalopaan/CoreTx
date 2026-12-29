// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/ui/detail/font_6x10.hpp"
#include "coretx/ui/detail/micro_font.hpp"
#include "coretx/ui/translation.hpp"
#include "coretx/ui/ui.hpp"

#include <algorithm>
#include <type_traits>
#include <utility>

namespace coretx::ui {
namespace detail {

inline constexpr int header_height = 16;
inline constexpr int footer_y = 48;
inline constexpr int row_height = 10;
inline constexpr std::size_t visible_rows = 3;
inline constexpr int header_split = 56;

template <typename Value>
[[nodiscard]] constexpr const char* set_bounded(Value& target, const int value) noexcept {
    return target.try_set(value) ? nullptr : "VALUE OUT OF RANGE";
}

constexpr int touch_zone(const int x, const int y) noexcept {
    return y < header_height ? x < header_split ? 0 : 1
           : y >= footer_y   ? 2 + x / 32
                             : 6 + (y - header_height) / row_height;
}

inline constexpr std::array<std::string_view, analog_count> analog_names{
    "RH", "RV", "LV", "LH", firmware::features::x9e ? "F1" : "VRA",
    firmware::features::x9e ? "F2" : "VRB", "SA", "SB", "SC", "SD",
    firmware::features::x9e ? "S1" : "VRC", firmware::features::x9e ? "S2" : "VRD",
    firmware::features::x9e ? "LS" : "VRE", firmware::features::x9e ? "RS" : "VRF",
    firmware::features::x9e ? "F3" : "VRG", firmware::features::x9e ? "F4" : "A16",
    "VRH", "VRI", "VRJ", "VRK", "VRL", "VRM"};
inline constexpr std::array<std::string_view, 10> input_fields{
    "SOURCE", "WEIGHT %", "EXPO %", "OFFSET %", "TRIM",
    "SIDE",   "INVERT",   "TARGET", "SWITCH",   "CURVE"};
inline constexpr std::array<std::string_view, 9> mix_fields{
    "SOURCE", "WEIGHT %", "OFFSET %", "MODE", "TRIM", "INVERT", "TARGET", "SWITCH", "CURVE"};
inline constexpr std::uint8_t input_curve_field = 9;
inline constexpr std::uint8_t mix_curve_field = 8;
inline constexpr std::array<std::string_view, 2> curve_fields{"X %", "Y %"};
inline constexpr std::array<std::string_view, 11> tank_fields{
    "ENABLED", "DRIVE",     "STEERING",  "LEFT CH", "RIGHT CH", "STEER %",
    "HYST %",  "STEER REV", "3RD MOTOR", "3RD CH",  "3RD CURVE"};
inline constexpr std::array<std::string_view, 4> output_fields{"MIN %", "MAX %", "SUB %",
                                                               "REVERSE"};
inline constexpr std::array<std::string_view, 3> monitor_fields{"INPUT", "MIX", "OUTPUT"};
inline constexpr std::array<std::string_view, 5> action_names{"ADD", "DUPLICATE", "DELETE",
                                                              "MOVE UP", "MOVE DOWN"};
inline constexpr std::array<std::uint8_t, 10> input_field_order{7, 0, 1, 2, 3, 4, 5, 6, 8, 9};
inline constexpr std::array<std::uint8_t, 9> mix_field_order{6, 0, 1, 2, 3, 4, 5, 7, 8};

constexpr int extra_field(const Page& page, const std::uint8_t field) noexcept {
    // 0 target, 1 switch condition.
    return (page == Page::inputs) && (field >= 7) && (field <= 8)  ? static_cast<int>(field) - 7
           : (page == Page::mixes) && (field >= 6) && (field <= 7) ? static_cast<int>(field) - 6
                                                                   : -1;
}

struct ActionResult {
    std::size_t selected{};
    const char* error{};
};

constexpr const char* tank_error_message(const ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::tank_conflict:
        return tr::tank_conflict;
    case ErrorCode::tank_settings:
        return tr::tank_settings_invalid;
    case ErrorCode::capacity:
        return tr::tank_capacity;
    case ErrorCode::curve_capacity:
        return tr::tank_curve_capacity;
    default:
        return error_message(error);
    }
}

constexpr std::string_view tank_label(const MixRole role) noexcept {
    return role == MixRole::tank_drive     ? "TANK DRIVE"
           : role == MixRole::tank_forward ? "TANK FWD"
           : role == MixRole::tank_third   ? "TANK MOTOR 3"
                                           : "TANK REV";
}

constexpr int tank_value(const TankMixer& tank, const std::size_t row) noexcept {
    switch (row) {
    case 0:
        return tank.enabled;
    case 1:
        return tank.drive_input;
    case 2:
        return tank.steering_input;
    case 3:
        return tank.left_channel;
    case 4:
        return tank.right_channel;
    case 5:
        return tank.steering_percent;
    case 6:
        return tank.hysteresis_percent;
    case 7:
        return tank.reverse_steering;
    case 8:
        return tank.third_motor;
    case 9:
        return tank.third_channel;
    default:
        return tank.third_curve;
    }
}

template <typename Draft>
constexpr const TankMixer& tank_settings(const Draft& draft, const TankMixer& model,
                                         const bool editing) noexcept {
    if constexpr (firmware::features::tankmix) {
        if (editing) {
            return draft;
        }
    }
    return model;
}

template <typename Draft>
constexpr void begin_tank_edit(Draft& draft, const TankMixer& model) noexcept {
    if constexpr (firmware::features::tankmix) {
        draft = model;
    }
}

template <typename Draft>
constexpr void set_tank_value(Draft& draft, const std::size_t row, const int value) noexcept {
    if constexpr (firmware::features::tankmix) {
        switch (row) {
        case 0:
            draft.enabled = value != 0;
            break;
        case 1:
            draft.drive_input = static_cast<std::uint8_t>(value);
            break;
        case 2:
            draft.steering_input = static_cast<std::uint8_t>(value);
            break;
        case 3:
            draft.left_channel = static_cast<std::uint8_t>(value);
            break;
        case 4:
            draft.right_channel = static_cast<std::uint8_t>(value);
            break;
        case 5:
            draft.steering_percent = static_cast<std::uint8_t>(value);
            break;
        case 6:
            draft.hysteresis_percent = static_cast<std::uint8_t>(value);
            break;
        case 7:
            draft.reverse_steering = value != 0;
            break;
        case 8:
            draft.third_motor = value != 0;
            break;
        case 9:
            draft.third_channel = static_cast<std::uint8_t>(value);
            break;
        }
    }
}

template <typename Line, std::size_t Capacity>
constexpr ActionResult retarget(FixedVector<Line, Capacity>& lines, const std::size_t selected,
                                const int destination) noexcept {
    const auto count = lines.size();
    if constexpr (firmware::features::tankmix && std::is_same_v<Line, MixLine>) {
        if (lines[selected].role != MixRole::manual) {
            return {selected, "TANK READ ONLY"};
        }
        for (const auto& line : lines) {
            if ((line.role != MixRole::manual) && (line.destination == destination)) {
                return {selected, "TANK CHANNEL"};
            }
        }
    }
    if (lines[selected].destination == destination) {
        return {selected, nullptr};
    }
    auto line = lines[selected];
    line.destination = static_cast<std::uint8_t>(destination);
    for (auto i{selected}; (i + 1) < count; ++i) {
        lines[i] = lines[i + 1];
    }
    std::size_t insertion{};
    while (((insertion + 1) < count) && (lines[insertion].destination <= destination)) {
        ++insertion;
    }
    for (auto i{count - 1}; i > insertion; --i) {
        lines[i] = lines[i - 1];
    }
    lines[insertion] = line;
    return {insertion, nullptr};
}

template <typename Line, std::size_t Capacity>
constexpr ActionResult edit_lines(FixedVector<Line, Capacity>& lines, const std::size_t selected,
                                  const LineAction& action) noexcept {
    const auto count = lines.size();
    if constexpr (firmware::features::tankmix && std::is_same_v<Line, MixLine>) {
        if ((count != 0) && (lines[selected].role != MixRole::manual) &&
            (action != LineAction::add)) {
            return {selected, "TANK READ ONLY"};
        }
    }
    if ((action == LineAction::add) || (action == LineAction::duplicate)) {
        if (count == Capacity) {
            return {selected, "LIST FULL"};
        }
        if ((action == LineAction::duplicate) && (count == 0)) {
            return {0, "NO LINE"};
        }
        Line line{};
        std::size_t insertion{};
        if (action == LineAction::duplicate) {
            line = lines[selected];
            insertion = selected + 1;
        } else {
            if constexpr (std::is_same_v<Line, InputLine>) {
                line.trim = TrimSource::none;
            }
            line.destination = count == 0 ? 0 : lines[selected].destination;
            if constexpr (firmware::features::tankmix && std::is_same_v<Line, MixLine>) {
                if ((count != 0) && (lines[selected].role != MixRole::manual)) {
                    std::size_t destination{};
                    for (; destination < channel_count; ++destination) {
                        bool reserved{};
                        for (const auto& existing : lines) {
                            reserved = reserved || ((existing.role != MixRole::manual) &&
                                                    (existing.destination == destination));
                        }
                        if (!reserved) {
                            break;
                        }
                    }
                    if (destination == channel_count) {
                        return {selected, "NO FREE CHANNEL"};
                    }
                    line.destination = static_cast<std::uint8_t>(destination);
                }
            }
            while ((insertion < count) && (lines[insertion].destination <= line.destination)) {
                ++insertion;
            }
        }
        if (!lines.try_insert(insertion, line)) {
            return {selected, "CANNOT INSERT"};
        }
        return {insertion, nullptr};
    }
    if (count == 0) {
        return {0, "NO LINE"};
    }
    if (action == LineAction::erase) {
        if (!lines.try_erase(selected)) {
            return {selected, "CANNOT DELETE"};
        }
        return {lines.empty() ? 0 : std::min(selected, lines.size() - 1), nullptr};
    }
    if (action == LineAction::move_up) {
        if ((selected == 0) || (lines[selected - 1].destination != lines[selected].destination)) {
            return {selected, "FIRST IN TARGET"};
        }
        std::swap(lines[selected], lines[selected - 1]);
        return {selected - 1, nullptr};
    }
    if (((selected + 1) >= count) ||
        (lines[selected + 1].destination != lines[selected].destination)) {
        return {selected, "LAST IN TARGET"};
    }
    std::swap(lines[selected], lines[selected + 1]);
    return {selected + 1, nullptr};
}

constexpr std::size_t page_index(const Page& page) noexcept {
    return static_cast<std::size_t>(page);
}

constexpr int field_count(const Page& page) noexcept {
    switch (page) {
    case Page::inputs:
        return static_cast<int>(input_fields.size());
    case Page::mixes:
        return static_cast<int>(mix_fields.size());
    case Page::outputs:
        return static_cast<int>(output_fields.size());
    case Page::monitor:
        return static_cast<int>(monitor_fields.size());
    case Page::curves:
        return static_cast<int>(curve_fields.size());
    case Page::tank:
        return firmware::features::tankmix ? 1 : 0;
    case Page::controls:
        return 0;
    }
    return 0;
}

constexpr std::uint8_t next_field(const Page& page, const std::uint8_t current,
                                  const int direction) noexcept {
    const auto advance = [current, direction](const auto& order) constexpr {
        for (std::size_t i{0}; i < order.size(); ++i) {
            if (order[i] == current) {
                const auto next = (static_cast<int>(i) + direction +
                                   static_cast<int>(order.size())) %
                                  static_cast<int>(order.size());
                return order[static_cast<std::size_t>(next)];
            }
        }
        return current;
    };
    if (page == Page::inputs) {
        return advance(input_field_order);
    }
    if (page == Page::mixes) {
        return advance(mix_field_order);
    }
    const auto count = field_count(page);
    return static_cast<std::uint8_t>((current + direction + count) % count);
}

constexpr std::uint8_t ordered_field(const Page& page, const std::size_t position) noexcept {
    if (page == Page::inputs) {
        return input_field_order[position];
    }
    if (page == Page::mixes) {
        return mix_field_order[position];
    }
    return static_cast<std::uint8_t>(position);
}

constexpr std::size_t field_position(const Page& page, const std::size_t field) noexcept {
    const auto count = static_cast<std::size_t>(field_count(page));
    for (std::size_t position{0}; position < count; ++position) {
        if (ordered_field(page, position) == field) {
            return position;
        }
    }
    return field;
}

// Choices: analogs, switches/trim rockers, M11..M48, MAX, then inputs.
inline constexpr int source_switch_choices =
    static_cast<int>(switch_count + multiswitch_switch_count + 1);
inline constexpr int source_choices = static_cast<int>(analog_count) + source_switch_choices + 1;

constexpr int source_choice(const Source& source, const bool allow_inputs) noexcept {
    switch (source.kind) {
    case SourceKind::analog:
        return source.index;
    case SourceKind::switch_position:
        return static_cast<int>(analog_count) +
               (source.index == dashboard_switch_index
                    ? source_switch_choices - 1
                : multiswitch_index(source.index)
                    ? source.index - static_cast<int>(logical_switch_count)
                    : source.index);
    case SourceKind::maximum:
        return source_choices - 1;
    case SourceKind::input:
        return allow_inputs ? source_choices + source.index : 0;
    }
    return 0;
}

constexpr Source select_source(int choice, const bool inverted) noexcept {
    if (choice < static_cast<int>(analog_count)) {
        return {SourceKind::analog, static_cast<std::uint8_t>(choice), inverted};
    }
    choice -= static_cast<int>(analog_count);
    if (choice < source_switch_choices) {
        if (choice == source_switch_choices - 1) {
            return {SourceKind::switch_position, dashboard_switch_index, inverted};
        }
        if (choice >= static_cast<int>(switch_count)) {
            choice += static_cast<int>(logical_switch_count);
        }
        return {SourceKind::switch_position, static_cast<std::uint8_t>(choice), inverted};
    }
    if (choice == source_switch_choices) {
        return {SourceKind::maximum, 0, inverted};
    }
    return {SourceKind::input, static_cast<std::uint8_t>(choice - source_switch_choices - 1),
            inverted};
}

constexpr void indexed_label(Framebuffer& display, const int x, const int y,
                             const std::string_view& prefix, const std::size_t index,
                             const bool ink) noexcept {
    display.text(x, y, prefix, ink);
    const int right =
        x + (static_cast<int>(prefix.size()) + (index >= 9 ? 2 : 1)) * display.character_width();
    display.number(right, y, static_cast<std::int32_t>(index + 1), ink);
}

constexpr void activity_marker(Framebuffer& display, const int y, const bool active,
                               const bool ink) noexcept {
    display.rectangle(0, y + 2, 4, 5, ink);
    if (!active) {
        display.rectangle(1, y + 3, 2, 3, !ink);
    }
}

// Switch sources need the board's names; without them they are shown as "?".
constexpr void draw_source(Framebuffer& display, const int x, const int y, const Source& source,
                           const bool ink, const SwitchNames* const names) noexcept {
    switch (source.kind) {
    case SourceKind::analog:
        display.text(x, y, source.index < analog_count ? analog_names[source.index] : "?", ink);
        break;
    case SourceKind::input:
        indexed_label(display, x, y, "I", source.index, ink);
        break;
    case SourceKind::switch_position: {
        if (source.index == dashboard_switch_index) {
            display.text(x, y, "DSH", ink);
        } else if (logical_index(source.index)) {
            indexed_label(display, x, y, "L", source.index - switch_count, ink);
        } else if (multiswitch_index(source.index)) {
            const auto index = source.index - multiswitch_switch_base;
            const char label[]{'M', static_cast<char>('1' + index / multiswitch_function_count),
                               static_cast<char>('1' + index % multiswitch_function_count)};
            display.text(x, y, {label, sizeof(label)}, ink);
        } else {
            display.text(
                x, y, names && (source.index < switch_count) ? (*names)[source.index] : "?", ink);
        }
        break;
    }
    case SourceKind::maximum:
        display.text(x, y, "MAX", ink);
        break;
    }
}

constexpr void control_label(Framebuffer& display, const int y, const std::size_t index,
                             const bool ink, const std::size_t analogs,
                             const SwitchNames* const names) noexcept {
    if (index < analogs) {
        display.text(1, y, analog_names[index], ink);
    } else if (index < (analogs + switch_count)) {
        draw_source(
            display, 1, y,
            {SourceKind::switch_position, static_cast<std::uint8_t>(index - analogs), false}, ink,
            names);
    } else {
        draw_source(display, 1, y,
                    {SourceKind::analog, static_cast<std::uint8_t>(index - analogs - switch_count)},
                    ink, names);
    }
}


constexpr void bar(Framebuffer& display, const int y, const std::int32_t value, const int range,
                   const bool ink) noexcept {
    constexpr int center = 52;
    const int amount =
        static_cast<int>(std::clamp<std::int32_t>(value, -range, range) * 20 / range);
    display.rectangle(center, y + 1, 1, 5, ink);
    display.rectangle(amount < 0 ? center + amount : center, y + 2,
                      amount < 0 ? -amount + 1 : amount + 1, 3, ink);
}

constexpr void draw_trim(Framebuffer& display, const int y, const TrimSource& source,
                         const bool ink) noexcept {
    if (source == TrimSource::automatic) {
        display.text(98, y, "AUTO", ink);
    } else if (source == TrimSource::none) {
        display.text(98, y, "NONE", ink);
    } else {
        draw_source(display, 98, y,
                    {SourceKind::analog,
                     static_cast<std::uint8_t>(std::to_underlying(source) -
                                               std::to_underlying(TrimSource::stick1))},
                    ink, nullptr);
    }
}

} // namespace detail

template <bool SinglePage>
constexpr void BasicFramebuffer<SinglePage>::clip_page(const std::uint8_t page) noexcept {
    clipped_page_ = static_cast<std::uint8_t>(std::min<int>(page, height / 8 - 1) + !SinglePage);
}

template <bool SinglePage>
constexpr void BasicFramebuffer<SinglePage>::clear() noexcept {
    if (SinglePage || clipped_page_ == 0) {
        pixels_.fill(0);
    } else {
        std::fill_n(pixels_.begin() + (clipped_page_ - 1) * width, width, 0);
    }
}

template <bool SinglePage>
constexpr void BasicFramebuffer<SinglePage>::pixel(const int x, const int y, const bool ink) noexcept {
    if ((x < 0) || (y < 0) || (x >= width) || (y >= height)) {
        return;
    }
    if (!page_visible(static_cast<std::size_t>(y / 8))) {
        return;
    }
    auto& byte = pixels_[offset(static_cast<std::size_t>(y / 8), static_cast<std::size_t>(x))];
    const auto mask = static_cast<std::uint8_t>(1U << (y % 8));
    byte = ink ? static_cast<std::uint8_t>(byte | mask)
               : static_cast<std::uint8_t>(byte & static_cast<std::uint8_t>(~mask));
}

template <bool SinglePage>
constexpr bool BasicFramebuffer<SinglePage>::pixel_at(const int x, const int y) const noexcept {
    if ((x < 0) || (y < 0) || (x >= width) || (y >= height)) {
        return false;
    }
    if (SinglePage && y / 8 != clipped_page_) {
        return false;
    }
    return (pixels_[offset(static_cast<std::size_t>(y / 8), static_cast<std::size_t>(x))] &
            (1U << (y % 8))) != 0;
}

template <bool SinglePage>
constexpr void BasicFramebuffer<SinglePage>::rectangle(const int x, const int y, const int w,
                                                       const int h, const bool ink) noexcept {
    fill(x, y, w, h, ink ? Fill::set : Fill::clear);
}

template <bool SinglePage>
constexpr void BasicFramebuffer<SinglePage>::invert(const int x, const int y, const int w,
                                                    const int h) noexcept {
    fill(x, y, w, h, Fill::invert);
}

template <bool SinglePage>
constexpr void BasicFramebuffer<SinglePage>::fill(const int x, const int y, const int w,
                                                  const int h, const Fill mode) noexcept {
    if ((w <= 0) || (h <= 0) || (x >= width) || (y >= height)) {
        return;
    }
    const int left = std::max(x, 0);
    const bool whole_screen = !SinglePage && (clipped_page_ == 0);
    const int clip_top = whole_screen ? 0 : (clipped_page_ - !SinglePage) * 8;
    const int clip_bottom = whole_screen ? height : clip_top + 8;
    const int top = std::max(y, clip_top);
    const int right = x >= (width - w) ? width : x + w;
    const int bottom = std::min(y >= (height - h) ? height : y + h, clip_bottom);
    if ((right <= left) || (bottom <= top)) {
        return;
    }
    for (int page{top / 8}; page <= ((bottom - 1) / 8); ++page) {
        const auto first = static_cast<unsigned>(std::max(top - page * 8, 0));
        const auto last = static_cast<unsigned>(std::min(bottom - page * 8, 8));
        const auto mask = static_cast<std::uint8_t>((0xFFU << first) & (0xFFU >> (8U - last)));
        for (int column{left}; column < right; ++column) {
            auto& byte = pixels_[offset(static_cast<std::size_t>(page), static_cast<std::size_t>(column))];
            byte = mode == Fill::set     ? static_cast<std::uint8_t>(byte | mask)
                   : mode == Fill::clear ? static_cast<std::uint8_t>(byte & ~mask)
                                         : static_cast<std::uint8_t>(byte ^ mask);
        }
        if constexpr (SinglePage) {
            break;
        }
    }
}

template <bool SinglePage>
constexpr void BasicFramebuffer<SinglePage>::text(int x, const int y,
                                                  const std::string_view value,
                                                  const bool ink) noexcept {
    const int glyph_top = SinglePage ? std::max(y, -9) - clipped_page_ * 8 : y;
    if ((glyph_top <= -(compact_ ? 6 : 9)) || (glyph_top >= (SinglePage ? 8 : height))) {
        return;
    }
    if constexpr (!SinglePage) {
        if ((clipped_page_ != 0) &&
            ((y >= (clipped_page_ * 8)) || (y <= ((clipped_page_ - 1) * 8 - (compact_ ? 6 : 9))))) {
            return;
        }
    }
    const auto page = static_cast<std::size_t>(std::max(glyph_top, 0) / 8);
    const auto shift = static_cast<unsigned>(std::max(glyph_top, 0) % 8);
    const auto clipped = static_cast<unsigned>(std::max(-glyph_top, 0));
    const int advance = character_width();
    for (const char ch : value) {
        if (x >= width) {
            break;
        }
        const auto index =
            static_cast<std::size_t>((ch >= ' ') && (ch <= '~') ? ch - ' ' : '?' - ' ');
        const auto* glyph = compact_ ? detail::micro_font_columns[index].data()
                                     : detail::font_columns[index].data();
        const unsigned ninth_row = compact_ ? 0U : glyph[5];
        for (int column{0}; column < advance - 1; ++column) {
            if (((x + column) < 0) || ((x + column) >= width)) {
                continue;
            }
            const auto glyph_bits = glyph[column] | ((ninth_row >> (4 - column) & 1U) << 8);
            const auto bits = static_cast<std::uint16_t>(
                SinglePage ? (glyph_bits << 8) >> (8 - glyph_top)
                           : (glyph_bits >> clipped) << shift);
            if (bits == 0) {
                continue;
            }
            const auto screen_x = static_cast<std::size_t>(x + column);
            const auto low = static_cast<std::uint8_t>(bits);
            if (SinglePage || page_visible(page)) {
                auto& byte = pixels_[offset(page, screen_x)];
                byte = ink ? static_cast<std::uint8_t>(byte | low)
                           : static_cast<std::uint8_t>(byte & ~low);
            }
            const auto high = static_cast<std::uint8_t>(bits >> 8);
            if (!SinglePage && (high != 0) && ((page + 1) < (height / 8)) &&
                page_visible(page + 1)) {
                auto& byte = pixels_[offset(page + 1, screen_x)];
                byte = ink ? static_cast<std::uint8_t>(byte | high)
                           : static_cast<std::uint8_t>(byte & ~high);
            }
        }
        x += advance;
    }
}

template <bool SinglePage>
constexpr void BasicFramebuffer<SinglePage>::number(const int right, const int y,
                                                    const std::int32_t value,
                                                    const bool ink) noexcept {
    const auto magnitude =
        value < 0 ? 0U - static_cast<std::uint32_t>(value) : static_cast<std::uint32_t>(value);
    render_number(right, y, magnitude, value < 0, ink);
}

template <bool SinglePage>
constexpr void BasicFramebuffer<SinglePage>::unsigned_number(const int right, const int y,
                                                             const std::uint32_t value,
                                                             const bool ink) noexcept {
    render_number(right, y, value, false, ink);
}

template <bool SinglePage>
constexpr void BasicFramebuffer<SinglePage>::render_number(const int right, const int y,
                                                           std::uint32_t magnitude,
                                                           const bool negative, const bool ink) noexcept {
    char buffer[12]{};
    std::size_t start = sizeof(buffer);
    do {
        buffer[--start] = static_cast<char>('0' + magnitude % 10);
        magnitude /= 10;
    } while (magnitude != 0);
    if (negative) {
        buffer[--start] = '-';
    }
    const std::string_view number{buffer + start, sizeof(buffer) - start};
    text(right - static_cast<int>(number.size()) * character_width(), y, number, ink);
}

constexpr std::size_t ModelEditor::row_count(const Model& model) const noexcept {
    switch (page_) {
    case Page::controls:
        return control_analog_count() + switch_count + trim_count;
    case Page::inputs:
        return model.inputs.size();
    case Page::mixes:
        return model.mixes.size();
    case Page::outputs:
        return channel_count;
    case Page::monitor:
        return fields_[4] == 0 ? input_count : channel_count;
    case Page::curves:
        return 5;
    case Page::tank:
        return firmware::features::tankmix ? detail::tank_fields.size() : 0;
    }
    return 0;
}

constexpr std::size_t ModelEditor::row(const Model& model) const noexcept {
    const auto count = row_count(model);
    return count == 0 ? 0 : std::min<std::size_t>(rows_[detail::page_index(page_)], count - 1);
}

constexpr std::size_t ModelEditor::first_row(const Model& model) const noexcept {
    const auto count = row_count(model);
    return std::min<std::size_t>(first_rows_[detail::page_index(page_)],
                                 count > detail::visible_rows ? count - detail::visible_rows : 0);
}

constexpr void ModelEditor::reveal_row(const Model& model) noexcept {
    auto first = first_row(model);
    const auto selected = row(model);
    if (selected < first) {
        first = selected;
    } else if (selected >= (first + detail::visible_rows)) {
        first = selected - detail::visible_rows + 1;
    }
    first_rows_[detail::page_index(page_)] = static_cast<std::uint8_t>(first);
}

constexpr int ModelEditor::value(const Model& model, const std::uint8_t field) const noexcept {
    const auto selected = row(model);
    if (firmware::features::tankmix && (page_ == Page::tank)) {
        return detail::tank_value(detail::tank_settings(tank_draft_, model.tank, editing_),
                                  selected);
    }
    const int extra = detail::extra_field(page_, field);
    if (extra >= 0) {
        const auto condition = page_ == Page::inputs ? model.inputs[selected].condition
                                                     : model.mixes[selected].condition;
        switch (extra) {
        case 0:
            return editing_ && (field == selected_field()) ? pending_destination_
                   : page_ == Page::inputs                 ? model.inputs[selected].destination
                                                           : model.mixes[selected].destination;
        case 1:
            return detail::condition_choice(condition);
        }
    }
    if (page_ == Page::inputs) {
        const auto& line = model.inputs[selected];
        switch (field) {
        case 0:
            return detail::source_choice(line.source, false);
        case 1:
            return line.weight_percent.value();
        case 2:
            return line.expo_percent.value();
        case 3:
            return line.offset_percent.value();
        case 4:
            return static_cast<int>(line.trim);
        case 5:
            return static_cast<int>(line.side);
        case 6:
            return line.source.inverted;
        case detail::input_curve_field:
            return line.curve;
        }
    } else if (page_ == Page::mixes) {
        const auto& line = model.mixes[selected];
        switch (field) {
        case 0:
            return detail::source_choice(line.source, true);
        case 1:
            return line.weight_percent.value();
        case 2:
            return line.offset_percent.value();
        case 3:
            return static_cast<int>(line.multiplex);
        case 4:
            return line.carry_trim;
        case 5:
            return line.source.inverted;
        case detail::mix_curve_field:
            return line.curve;
        }
    } else if (page_ == Page::outputs) {
        const auto& output = model.outputs[selected];
        switch (field) {
        case 0:
            return output.minimum_permille.value();
        case 1:
            return output.maximum_permille.value();
        case 2:
            return output.subtrim_permille.value();
        case 3:
            return output.reversed;
        }
    } else if (page_ == Page::curves) {
        const auto& curve = model.curves[curve_slot_];
        return field == 1      ? curve.y[selected]
               : selected == 0 ? -100
               : selected == 4 ? 100
                               : curve.x[selected - 1];
    }
    return 0;
}

constexpr void ModelEditor::set_value(Model& model, const int value) noexcept {
    const auto selected = row(model);
    if (managed_mix(model)) {
        notice_ = "TANK READ ONLY";
        return;
    }
    if (firmware::features::tankmix && (page_ == Page::tank)) {
        detail::set_tank_value(tank_draft_, selected, value);
        return;
    }
    const auto field = fields_[detail::page_index(page_)];
    const int extra = detail::extra_field(page_, field);
    if (extra >= 0) {
        auto& condition = page_ == Page::inputs ? model.inputs[selected].condition
                                                : model.mixes[selected].condition;
        switch (extra) {
        case 0:
            pending_destination_ = value;
            break;
        case 1:
            condition = detail::select_condition(value);
            break;
        }
        return;
    }
    if (page_ == Page::inputs) {
        auto& line = model.inputs[selected];
        switch (field) {
        case 0:
            line.source = detail::select_source(value, line.source.inverted);
            break;
        case 1:
            notice_ = detail::set_bounded(line.weight_percent, value);
            break;
        case 2:
            notice_ = detail::set_bounded(line.expo_percent, value);
            break;
        case 3:
            notice_ = detail::set_bounded(line.offset_percent, value);
            break;
        case 4:
            line.trim = static_cast<TrimSource>(value);
            break;
        case 5:
            line.side = static_cast<InputSide>(value);
            break;
        case 6:
            line.source.inverted = value != 0;
            break;
        case detail::input_curve_field:
            line.curve = static_cast<std::uint8_t>(value);
            break;
        }
    } else if (page_ == Page::mixes) {
        auto& line = model.mixes[selected];
        switch (field) {
        case 0:
            line.source = detail::select_source(value, line.source.inverted);
            break;
        case 1:
            notice_ = detail::set_bounded(line.weight_percent, value);
            break;
        case 2:
            notice_ = detail::set_bounded(line.offset_percent, value);
            break;
        case 3:
            line.multiplex = static_cast<Multiplex>(value);
            break;
        case 4:
            line.carry_trim = value != 0;
            break;
        case 5:
            line.source.inverted = value != 0;
            break;
        case detail::mix_curve_field:
            line.curve = static_cast<std::uint8_t>(value);
            break;
        }
    } else if (page_ == Page::outputs) {
        auto& output = model.outputs[selected];
        switch (field) {
        case 0:
            notice_ = detail::set_bounded(output.minimum_permille, value);
            break;
        case 1:
            notice_ = detail::set_bounded(output.maximum_permille, value);
            break;
        case 2:
            notice_ = detail::set_bounded(output.subtrim_permille, value);
            break;
        case 3:
            output.reversed = value != 0;
            break;
        }
    } else if (page_ == Page::curves) {
        auto& curve = model.curves[curve_slot_];
        if (field == 1) {
            curve.y[selected] = static_cast<std::int8_t>(value);
        } else if ((selected > 0) && (selected < 4)) {
            curve.x[selected - 1] = static_cast<std::int8_t>(value);
        }
    }
}

constexpr ModelEditor::FieldRange ModelEditor::field_range(const Model& model,
                                                           const bool coarse) const noexcept {
    const auto field = fields_[detail::page_index(page_)];
    int minimum{};
    int maximum{1};
    int step{1};
    const int extra = detail::extra_field(page_, field);
    if (extra == 0) {
        maximum = static_cast<int>(page_ == Page::inputs ? input_count : channel_count) - 1;
    } else if (page_ == Page::inputs) {
        if (field == 0) {
            maximum = detail::source_choices - 1;
        } else if ((field >= 1) && (field <= 3)) {
            constexpr std::array minima{InputWeight::minimum, ExpoPercent::minimum,
                                        InputOffset::minimum};
            constexpr std::array maxima{InputWeight::maximum, ExpoPercent::maximum,
                                        InputOffset::maximum};
            minimum = minima[field - 1U];
            maximum = maxima[field - 1U];
            step = coarse ? 10 : 1;
        } else if (field == 4) {
            maximum = static_cast<int>(TrimSource::stick4);
        } else if (field == 5) {
            maximum = static_cast<int>(InputSide::positive);
        } else if (field == detail::input_curve_field) {
            maximum = static_cast<int>(curve_count);
        }
    } else if (page_ == Page::mixes) {
        if (field == 0) {
            maximum = detail::source_choices + static_cast<int>(input_count) - 1;
        } else if ((field == 1) || (field == 2)) {
            minimum = field == 1 ? MixWeight::minimum : MixOffset::minimum;
            maximum = field == 1 ? MixWeight::maximum : MixOffset::maximum;
            step = coarse ? 10 : 1;
        } else if (field == 3) {
            maximum = static_cast<int>(Multiplex::replace);
        } else if (field == detail::mix_curve_field) {
            maximum = static_cast<int>(curve_count);
        }
    } else if ((page_ == Page::outputs) && (field < 3)) {
        const auto& output = model.outputs[row(model)];
        minimum = field == 0   ? TravelPermille::minimum
                  : field == 1 ? output.minimum_permille.value()
                               : SubtrimPermille::minimum;
        maximum = field == 0   ? output.maximum_permille.value()
                  : field == 1 ? TravelPermille::maximum
                               : SubtrimPermille::maximum;
        minimum = minimum / 10 + (minimum % 10 > 0);
        maximum = maximum / 10 - (maximum % 10 < 0);
        step = coarse ? 10 : 1;
    } else if (page_ == Page::curves) {
        minimum = -100;
        maximum = 100;
        step = coarse ? 10 : 1;
        if (field == 0) {
            const auto point = row(model);
            if ((point == 0) || (point == 4)) {
                return {value(model), value(model), 1};
            }
            const auto& curve = model.curves[curve_slot_];
            minimum = point == 1 ? -99 : curve.x[point - 2] + 1;
            maximum = point == 3 ? 99 : curve.x[point] - 1;
        }
    } else if (firmware::features::tankmix && (page_ == Page::tank)) {
        const auto selected = row(model);
        maximum = (selected == 0) || (selected == 7) || (selected == 8) ? 1
                  : selected == 9 ? static_cast<int>(channel_count) - 1
                  : selected <= 2 ? static_cast<int>(input_count) - 1
                  : selected <= 4 ? static_cast<int>(channel_count) - 1
                  : selected == 5 ? 100
                                  : 20;
        minimum = selected == 6 ? 1 : 0;
        step = coarse && (selected >= 5) ? 10 : 1;
    }
    return {minimum, maximum, step};
}

constexpr bool ModelEditor::source_available(const Source& source,
                                             const Model& model) const noexcept {
    const auto choices = switch_choices(model);
    return source.kind == SourceKind::analog ? (analog_sources_ & (1U << source.index)) != 0
           : source.kind == SourceKind::switch_position
               ? (source.index == dashboard_switch_index ? true
                  : source.index < switch_count ? (switch_sources_ & (1U << source.index)) != 0
                  : multiswitch_index(source.index)
                      ? (choices.multiswitch & (1U << (source.index - multiswitch_switch_base))) !=
                            0
                      : false)
               : true;
}


constexpr void ModelEditor::change(Model& model, const int direction, const bool coarse) noexcept {
    const auto field = selected_field();
    if (detail::extra_field(page_, field) == 1) {
        const auto current = value(model);
        const auto next =
            detail::step_condition(current, direction, switch_choices(model), condition_count + 1);
        if (next != current) {
            set_value(model, next);
        }
        return;
    }
    const auto [minimum, maximum, step] = field_range(model, coarse);
    if ((page_ == Page::outputs) && (field < 3)) {
        if (minimum > maximum) {
            return;
        }
        const auto current = value(model);
        const auto percent = detail::to_percent(current, 1000);
        const auto next = std::clamp(percent + direction * step, minimum, maximum);
        const auto raw = detail::from_percent(next, 1000);
        if ((next != percent) && ((raw - current) * direction > 0)) {
            set_value(model, raw);
        }
        return;
    }
    auto current = value(model);
    if (line_page() && field == 0) {
        current = detail::source_choice(
            resolve_source(detail::select_source(current, false), analog_sources_, switch_sources_),
            page_ == Page::mixes);
    }
    int next = std::clamp(current + direction * step, minimum, maximum);
    if (line_page() && (field == 0)) {
        for (;;) {
            const auto source = detail::select_source(next, false);
            if (source_available(source, model)) {
                break;
            }
            next += direction;
            if ((next < minimum) || (next > maximum)) {
                return;
            }
        }
    }
    set_value(model, next);
}

constexpr detail::SwitchChoices ModelEditor::switch_choices(const Model& model) const noexcept {
    detail::SwitchChoices choices{switch_sources_, six_position_sources_, three_position_sources_,
                                  multiswitch_sources_, 0, true};
    const auto virtual_switches = condition_switch_mask(analog_sources_, 0) & ~switch_sources_;
    choices.switches |= virtual_switches;
    choices.middle |= virtual_switches;
    for (std::size_t i{0}; i < logical_switch_count; ++i) {
        if (model.logical_switches[i].function != LogicalFunction::disabled) {
            choices.logical |= logical_bit(i);
        }
    }
    return choices;
}

constexpr bool ModelEditor::line_page() const noexcept {
    return (page_ == Page::inputs) || (page_ == Page::mixes);
}

constexpr void ModelEditor::begin_edit(const Model& model) noexcept {
    if (firmware::features::tankmix && (page_ == Page::tank) && (row(model) == 10)) {
        if (model.tank.third_curve != 0) {
            open_curve(static_cast<std::uint8_t>(model.tank.third_curve - 1));
        } else {
            notice_ = "ENABLE 3RD MOTOR FIRST";
        }
        return;
    }
    if (managed_mix(model)) {
        notice_ = "TANK READ ONLY";
        return;
    }
    if ((line_page() || (page_ == Page::curves)) && !validate(model)) {
        if (line_page()) {
            dialog_ = Dialog::actions;
        }
        notice_ = "INVALID MODEL";
        return;
    }
    if (firmware::features::tankmix && (page_ == Page::tank)) {
        detail::begin_tank_edit(tank_draft_, model.tank);
    }
    if ((page_ == Page::curves) && (selected_field() == 0) &&
        ((row(model) == 0) || (row(model) == 4))) {
        return;
    }
    saved_value_ = value(model);
    pending_destination_ = saved_value_;
    if (line_page()) {
        saved_condition_ = page_ == Page::inputs ? model.inputs[row(model)].condition
                                                 : model.mixes[row(model)].condition;
    }
    editing_ = true;
}

constexpr void ModelEditor::cancel_edit(Model& model) noexcept {
    if (firmware::features::tankmix && (page_ == Page::tank)) {
        editing_ = false;
        notice_ = nullptr;
        return;
    }
    set_value(model, saved_value_);
    if (line_page()) {
        auto& condition = page_ == Page::inputs ? model.inputs[row(model)].condition
                                                : model.mixes[row(model)].condition;
        condition = saved_condition_;
    }
    editing_ = false;
}

constexpr void ModelEditor::commit_edit(Model& model) noexcept {
    if (firmware::features::tankmix && (page_ == Page::tank)) {
        const auto& tank = detail::tank_settings(tank_draft_, model.tank, true);
        const bool changed = tank != model.tank;
        const auto status = configure_tank(model, tank);
        notice_ = status ? nullptr : detail::tank_error_message(status.code);
        if (!status) {
            return;
        }
        model_changed_ = model_changed_ || changed;
        editing_ = false;
        return;
    }
    if (detail::extra_field(page_, fields_[detail::page_index(page_)]) == 0) {
        const auto selected = row(model);
        const auto next = page_ == Page::inputs
                              ? detail::retarget(model.inputs, selected, pending_destination_)
                              : detail::retarget(model.mixes, selected, pending_destination_);
        notice_ = next.error;
        if (notice_) {
            return;
        }
        rows_[detail::page_index(page_)] = static_cast<std::uint8_t>(next.selected);
    }
    model_changed_ = model_changed_ || (value(model) != saved_value_);
    editing_ = false;
    reveal_row(model);
}

constexpr void ModelEditor::perform_action(Model& model) noexcept {
    if (managed_mix(model) && (action_ != LineAction::add)) {
        notice_ = "TANK READ ONLY";
        return;
    }
    if (!validate(model)) {
        notice_ = "INVALID MODEL";
        return;
    }
    if ((action_ == LineAction::erase) && (dialog_ != Dialog::delete_line)) {
        if (row_count(model) == 0) {
            notice_ = "NO LINE";
            return;
        }
        confirm_delete_ = false;
        dialog_ = Dialog::delete_line;
        return;
    }
    const auto selected = row(model);
    const auto result = page_ == Page::inputs ? detail::edit_lines(model.inputs, selected, action_)
                                              : detail::edit_lines(model.mixes, selected, action_);
    notice_ = result.error;
    if (!notice_) {
        model_changed_ = true;
        rows_[detail::page_index(page_)] = static_cast<std::uint8_t>(result.selected);
        dialog_ = Dialog::none;
        reveal_row(model);
    }
}

constexpr void ModelEditor::adjust_control(Controls& controls, const int direction,
                                           const bool coarse) noexcept {
    const auto selected = static_cast<std::size_t>(rows_[0]);
    const auto analogs = control_analog_count();
    if (selected < analogs) {
        const int step = coarse ? 128 : 16;
        controls.analogs[selected] = static_cast<std::int16_t>(
            std::clamp(controls.analogs[selected] + direction * step, -1024, 1024));
    } else if (selected < (analogs + switch_count)) {
        auto& position = controls.switches[selected - analogs];
        position =
            static_cast<SwitchPosition>(std::clamp(static_cast<int>(position) + direction, -1, 1));
    } else {
        auto& trim = controls.trims[selected - analogs - switch_count];
        notice_ =
            detail::set_bounded(trim, std::clamp<int>(trim.value() + direction * (coarse ? 8 : 1),
                                                      TrimSteps::minimum, TrimSteps::maximum));
    }
}

constexpr void ModelEditor::handle(const Key& key, Model& model, Controls& controls,
                                   const bool coarse) noexcept {
    handle_key(key, model, &controls, coarse);
}

constexpr void ModelEditor::handle(const Key& key, Model& model, const bool coarse) noexcept {
    handle_key(key, model, nullptr, coarse);
}

constexpr void ModelEditor::handle_key(const Key& key, Model& model, Controls* const controls,
                                       const bool coarse) noexcept {
    if (key == Key::none) {
        return;
    }
    pointer_active_ = false;
    const auto index = detail::page_index(page_);
    if (dialog_ != Dialog::none) {
        if ((key == Key::next_page) || (key == Key::previous_page)) {
            dialog_ = Dialog::none;
            notice_ = nullptr;
        } else {
            if ((key == Key::back) || (key == Key::menu)) {
                dialog_ = (key == Key::back) && (dialog_ == Dialog::delete_line) ? Dialog::actions
                                                                                 : Dialog::none;
                notice_ = nullptr;
            } else if (dialog_ == Dialog::actions) {
                if ((key == Key::left) || (key == Key::up) || (key == Key::right) ||
                    (key == Key::down)) {
                    const int direction = (key == Key::left) || (key == Key::up) ? -1 : 1;
                    action_ =
                        static_cast<LineAction>((static_cast<int>(action_) + direction +
                                                 static_cast<int>(detail::action_names.size())) %
                                                static_cast<int>(detail::action_names.size()));
                    notice_ = nullptr;
                } else if (key == Key::enter) {
                    perform_action(model);
                }
            } else if ((key == Key::left) || (key == Key::up)) {
                confirm_delete_ = false;
            } else if ((key == Key::right) || (key == Key::down)) {
                confirm_delete_ = true;
            } else if (key == Key::enter) {
                if (confirm_delete_) {
                    perform_action(model);
                } else {
                    dialog_ = Dialog::actions;
                }
            }
            return;
        }
    }
    if ((key == Key::back) || (key == Key::next_page) || (key == Key::previous_page)) {
        if (editing_) {
            cancel_edit(model);
        }
        if (key != Key::back) {
            page_ = static_cast<Page>((index + (key == Key::next_page ? 1 : page_count - 1)) %
                                      page_count);
        }
        reveal_row(model);
        return;
    }
    if (key == Key::menu) {
        if ((page_ == Page::curves) && !editing_) {
            curve_slot_ = static_cast<std::uint8_t>((curve_slot_ + 1U) % curve_count);
        } else if (line_page() && !editing_) {
            dialog_ = Dialog::actions;
            action_ = LineAction::add;
            notice_ = nullptr;
        }
        return;
    }
    const auto count = row_count(model);
    if (count == 0) {
        return;
    }
    rows_[index] = static_cast<std::uint8_t>(row(model));
    if (editing_) {
        if ((key == Key::left) || (key == Key::right)) {
            change(model, key == Key::right ? 1 : -1, coarse);
        } else if (key == Key::enter) {
            commit_edit(model);
        }
        return;
    }
    if ((key == Key::up) && (rows_[index] > 0)) {
        --rows_[index];
    } else if ((key == Key::down) && ((rows_[index] + 1U) < count)) {
        ++rows_[index];
    } else if ((key == Key::left) || (key == Key::right)) {
        const int direction = key == Key::right ? 1 : -1;
        if (page_ == Page::controls) {
            if (controls) {
                adjust_control(*controls, direction, coarse);
            }
        } else {
            fields_[index] = detail::next_field(page_, fields_[index], direction);
            rows_[index] = static_cast<std::uint8_t>(row(model));
        }
    } else if (key == Key::enter) {
        if (page_ == Page::controls) {
            const auto selected = row(model);
            const auto analogs = control_analog_count();
            if (controls) {
                if (selected < analogs) {
                    controls->analogs[selected] = selected == 2 ? -resolution : 0;
                } else if (selected < (analogs + switch_count)) {
                    controls->switches[selected - analogs] = SwitchPosition::middle;
                } else {
                    controls->trims[selected - analogs - switch_count] = {};
                }
            }
        } else if (page_ != Page::monitor) {
            begin_edit(model);
        }
    }
    reveal_row(model);
}

template <typename Editor, typename State, typename... Context>
constexpr void ModelEditor::handle_pointer(Editor& editor, const PointerEvent& event, Model& model,
                                           State& controls, const bool coarse,
                                           Context&... context) noexcept {
    const auto dispatch = [&](const Key& key, const bool large = false) constexpr {
        editor.handle(key, model, controls, context..., large);
    };
    if ((event.kind == PointerKind::cancel) || (event.x < 0) || (event.y < 0) ||
        (event.x >= Framebuffer::width) || (event.y >= Framebuffer::height)) {
        pointer_active_ = false;
        return;
    }
    if (event.kind == PointerKind::press) {
        if (!pointer_active_) {
            pointer_active_ = true;
            pointer_dragged_ = false;
            pointer_x_ = event.x;
            pointer_y_ = event.y;
            scroll_y_ = event.y;
        }
        return;
    }
    if (!pointer_active_) {
        return;
    }
    const int origin_zone = detail::touch_zone(pointer_x_, pointer_y_);
    const int dx = event.x - pointer_x_;
    const int dy = event.y - pointer_y_;
    if ((dx <= -4) || (dx >= 4) || (dy <= -4) || (dy >= 4)) {
        pointer_dragged_ = true;
    }
    if ((page_ == Page::curves) && (pointer_y_ >= detail::header_height) &&
        (pointer_y_ < detail::footer_y)) {
        if ((event.kind == PointerKind::release) && !pointer_dragged_ && !editing_ &&
            (event.x < 70) && (event.y >= 17) && (event.y < 47)) {
            rows_[detail::page_index(page_)] = static_cast<std::uint8_t>((event.y - 17) / 6);
            fields_[detail::page_index(page_)] = event.x < 42 ? 0 : 1;
            dispatch(Key::enter);
        }
        if (event.kind == PointerKind::release) {
            pointer_active_ = false;
        }
        return;
    }
    if ((origin_zone < 6) && (detail::touch_zone(event.x, event.y) != origin_zone)) {
        pointer_active_ = false;
        return;
    }
    if (pointer_dragged_ && !editing_ && (dialog_ == Dialog::none) &&
        (pointer_y_ >= detail::header_height) && (pointer_y_ < detail::footer_y) &&
        (event.y >= detail::header_height) && (event.y < detail::footer_y)) {
        if (const int steps = (scroll_y_ - event.y) / detail::row_height; steps != 0) {
            const auto count = row_count(model);
            const int maximum =
                count > detail::visible_rows ? static_cast<int>(count - detail::visible_rows) : 0;
            const int first = std::clamp(static_cast<int>(first_row(model)) + steps, 0, maximum);
            const auto index = detail::page_index(page_);
            first_rows_[index] = static_cast<std::uint8_t>(first);
            if (count != 0) {
                rows_[index] = static_cast<std::uint8_t>(
                    std::clamp<int>(static_cast<int>(row(model)), first,
                                    std::min(first + static_cast<int>(detail::visible_rows),
                                             static_cast<int>(count)) -
                                        1));
            }
            scroll_y_ = event.y;
        }
    }
    if (event.kind != PointerKind::release) {
        return;
    }
    pointer_active_ = false;
    if (pointer_dragged_) {
        return;
    }
    if (origin_zone != detail::touch_zone(event.x, event.y)) {
        return;
    }
    if (dialog_ != Dialog::none) {
        if (event.y >= detail::footer_y) {
            constexpr std::array keys{Key::back, Key::left, Key::right, Key::enter};
            dispatch(keys[static_cast<std::size_t>(event.x / 32)]);
        }
        return;
    }
    if (event.y < detail::header_height) {
        if (event.x < detail::header_split) {
            dispatch(Key::next_page);
        } else if ((page_ == Page::curves) && (event.x < 80) && !editing_) {
            dispatch(Key::menu);
        } else if (!editing_ && (page_ != Page::controls)) {
            dispatch(Key::right);
        } else if constexpr (std::is_same_v<State, RawControls>) {
            if (page_ == Page::controls) {
                dispatch(Key::menu);
            }
        }
    } else if (event.y >= detail::footer_y) {
        switch (event.x / 32) {
        case 0:
            dispatch(editing_ ? Key::back : Key::previous_page);
            break;
        case 1:
            dispatch(Key::left, coarse);
            break;
        case 2:
            dispatch(Key::right, coarse);
            break;
        case 3:
            dispatch(page_ == Page::monitor     ? Key::next_page
                     : line_page() && !editing_ ? Key::menu
                                                : Key::enter);
            break;
        }
    } else if (!editing_ &&
               (event.y < (detail::header_height +
                           (detail::row_height * static_cast<int>(detail::visible_rows))))) {
        const auto selected =
            first_row(model) +
            static_cast<std::size_t>((event.y - detail::header_height) / detail::row_height);
        if (selected < row_count(model)) {
            rows_[detail::page_index(page_)] = static_cast<std::uint8_t>(selected);
            if ((pointer_x_ >= 90) && (event.x >= 90) && (page_ != Page::controls) &&
                (page_ != Page::monitor)) {
                dispatch(Key::enter);
            }
        }
    }
}

constexpr void ModelEditor::handle(const PointerEvent& event, Model& model, Controls& controls,
                                   const bool coarse) noexcept {
    handle_pointer(*this, event, model, controls, coarse);
}

constexpr void ModelEditor::render_curve(const Model& model, Framebuffer& display, const int top,
                                         const int height) const noexcept {
    if (!validate(model)) {
        display.small_text(0, top, "INVALID MODEL");
        return;
    }
    const auto& curve = model.curves[curve_slot_];
    const auto selected = row(model);
    const auto field = selected_field();
    const bool compact = display.character_width() == 4;
    display.compact(true);
    for (std::size_t point{0}; point < curve.y.size(); ++point) {
        const int y = top + static_cast<int>(point) * (height / 5);
        const int x = point == 0 ? -100 : point == 4 ? 100 : curve.x[point - 1];
        detail::indexed_label(display, 0, y, "P", point, true);
        for (int column{0}; column < 2; ++column) {
            const bool selected_cell = (point == selected) && (column == field);
            if (selected_cell) {
                display.rectangle(16 + column * 26, y, 24, height / 5);
            }
            display.number(38 + column * 26, y, column == 0 ? x : curve.y[point], !selected_cell);
        }
        if ((point == selected) && editing_) {
            display.text(66, y, "*");
        }
    }
    constexpr int left = 76;
    constexpr int width = Framebuffer::width - left - 2;
    const auto graph_y = [&](const int value) constexpr {
        return top + (resolution - value) * (height - 1) / (2 * resolution);
    };
    for (int x{left}; x <= left + width; x += 2) {
        display.pixel(x, graph_y(0));
    }
    for (int y{top}; y < top + height; y += 2) {
        display.pixel(left + width / 2, y);
    }
    int previous = graph_y(evaluate_curve(curve, -resolution));
    for (int column{0}; column <= width; ++column) {
        const int input = -resolution + column * (2 * resolution) / width;
        const int current = graph_y(evaluate_curve(curve, input));
        for (int y{std::min(previous, current)}; y <= std::max(previous, current); ++y) {
            display.pixel(left + column, y);
        }
        previous = current;
    }
    for (std::size_t point{0}; point < curve.y.size(); ++point) {
        const int x = point == 0 ? -100 : point == 4 ? 100 : curve.x[point - 1];
        const int px = left + (x + 100) * width / 200;
        const int py = top + (100 - curve.y[point]) * (height - 1) / 200;
        const int marker_top = std::max(top, py - 1);
        display.rectangle(px - 1, marker_top, 3, std::min(top + height, py + 2) - marker_top);
    }
    display.compact(compact);
}

constexpr void ModelEditor::render(const Model& model, const Controls& controls,
                                   const Evaluation& evaluation,
                                   Framebuffer& display) const noexcept {
    display.clear();
    constexpr int right = Framebuffer::width - 2;
    constexpr int footer_column = Framebuffer::width / 4;
    display.rectangle(0, 0, Framebuffer::width, detail::header_height);
    const auto index = detail::page_index(page_);
    const auto field = fields_[index];
    constexpr auto names = [] {
        std::array<std::string_view, page_count> result{"CONTROLS", "INPUT", "MIXER",
                                                        "OUTPUT",   "MON",   "CURVES"};
        if constexpr (firmware::features::tankmix) {
            result.back() = "TANK";
        }
        return result;
    }();
    display.text(1, 4, names[index], false);
    display.rectangle(detail::header_split - 1, 0, 1, detail::header_height, false);
    constexpr int field_x = detail::header_split + 2;
    switch (page_) {
    case Page::inputs:
        display.text(field_x, 4, detail::input_fields[field], false);
        break;
    case Page::mixes:
        display.text(field_x, 4, detail::mix_fields[field], false);
        break;
    case Page::outputs:
        display.text(field_x, 4, detail::output_fields[field], false);
        break;
    case Page::monitor:
        display.text(field_x, 4, detail::monitor_fields[field], false);
        break;
    case Page::curves:
        detail::indexed_label(display, field_x, 4, "C", curve_slot_, false);
        display.text(80, 4, detail::curve_fields[field], false);
        break;
    case Page::tank:
        if constexpr (firmware::features::tankmix) {
            display.text(field_x, 4, tank_reversed(evaluation.frame) ? "REV" : "FWD", false);
        }
        break;
    case Page::controls:
        break;
    }
    display.number(right, 4, static_cast<std::int32_t>(index + 1), false);
    display.rectangle(0, detail::footer_y, Framebuffer::width, 1);
    display.text(4, 53, "BACK");
    display.text(footer_column + (dialog_ == Dialog::delete_line ? 4 : 13), 53,
                 dialog_ == Dialog::delete_line ? "NO" : "-");
    display.text(2 * footer_column + (dialog_ == Dialog::delete_line ? 4 : 13), 53,
                 dialog_ == Dialog::delete_line ? "YES" : "+");
    display.text(3 * footer_column + 4, 53,
                 editing_ || (dialog_ != Dialog::none) ? "OK"
                 : page_ == Page::controls             ? "RST"
                 : page_ == Page::monitor              ? "PAGE"
                 : line_page()                         ? "MENU"
                                                       : "EDIT");
    for (int x{footer_column}; x < Framebuffer::width; x += footer_column) {
        display.rectangle(x, detail::footer_y, 1, 16);
    }
    if (dialog_ != Dialog::none) {
        display.rectangle(0, 0, Framebuffer::width, detail::header_height);
        display.text(1, 4, dialog_ == Dialog::actions ? "LINE ACTIONS" : "DELETE LINE?", false);
        if (dialog_ == Dialog::actions) {
            display.number(right, 4, static_cast<int>(action_) + 1, false);
            display.text(4, 20, detail::action_names[static_cast<std::size_t>(action_)]);
        } else {
            display.text(4, 20, confirm_delete_ ? "YES - DELETE" : "NO - KEEP");
        }
        if (row_count(model) == 0) {
            display.text(4, 30, "EMPTY LIST");
        } else {
            detail::indexed_label(display, 4, 30, "LINE ", row(model), true);
            const auto destination = page_ == Page::inputs ? model.inputs[row(model)].destination
                                                           : model.mixes[row(model)].destination;
            detail::indexed_label(display, 76, 30, page_ == Page::inputs ? "I" : "CH", destination,
                                  true);
        }
        if (notice_) {
            display.text(1, 40, notice_);
        }
        return;
    }
    if (!evaluation) {
        display.text(1, 18, "CALCULATION ERROR");
        display.text(1, 28, stage_name(evaluation.status.stage));
        display.number(right, 28, static_cast<std::int32_t>(evaluation.status.index));
        display.text(1, 38, error_message(evaluation.status.code));
        return;
    }
    if (page_ == Page::curves) {
        render_curve(model, display);
        return;
    }
    const auto selected = row(model);
    const auto first = first_row(model);
    for (std::size_t line{first};
         (line < row_count(model)) && (line < (first + detail::visible_rows)); ++line) {
        const int y =
            detail::header_height + 1 + static_cast<int>(line - first) * detail::row_height;
        const bool ink = line != selected;
        if (!ink) {
            display.rectangle(0, y - 1, Framebuffer::width, detail::row_height);
        }
        if (firmware::features::tankmix && (page_ == Page::tank)) {
            const auto& tank =
                detail::tank_settings(tank_draft_, model.tank, editing_ && (line == selected));
            const int current = detail::tank_value(tank, line);
            display.text(1, y, detail::tank_fields[line], ink);
            if ((line == 0) || (line == 7) || (line == 8)) {
                display.text(104, y, current ? "ON" : "OFF", ink);
            } else if ((line <= 4) || (line == 9)) {
                detail::indexed_label(display, 98, y, line <= 2 ? "I" : "CH",
                                      static_cast<std::size_t>(current), ink);
            } else if (line == 10) {
                if (current != 0) {
                    detail::indexed_label(display, 104, y, "C",
                                          static_cast<std::size_t>(current - 1), ink);
                } else {
                    display.text(104, y, "---", ink);
                }
            } else {
                display.number(right, y, current, ink);
            }
        } else if (page_ == Page::controls) {
            const auto analogs = control_analog_count();
            detail::control_label(display, y, line, ink, analogs, switch_names_);
            int current{};
            int range{resolution};
            if (line < analogs) {
                current = controls.analogs[line];
            } else if (line < (analogs + switch_count)) {
                current = static_cast<int>(controls.switches[line - analogs]);
                range = 1;
            } else {
                current = controls.trims[line - analogs - switch_count].value();
                range = TrimSteps::maximum;
            }
            detail::bar(display, y, current, range, ink);
            display.number(right, y, line < analogs ? detail::to_percent(current) : current, ink);
        } else if (page_ == Page::monitor) {
            const auto& frame = evaluation.frame;
            const auto current = field == 0   ? frame.inputs[line]
                                 : field == 1 ? frame.mixes[line].raw() / MixValue::scale
                                              : frame.channels[line];
            detail::indexed_label(display, 1, y, field == 0 ? "I" : "CH", line, ink);
            detail::bar(display, y, current, 1536, ink);
            display.number(right, y, detail::to_percent(current), ink);
        } else if ((page_ == Page::inputs) || (page_ == Page::mixes)) {
            const bool input = page_ == Page::inputs;
            const bool active = input ? evaluation.frame.active_input_lines[line]
                                      : evaluation.frame.active_mix_lines[line];
            detail::activity_marker(display, y, active, ink);
            if (firmware::features::tankmix && !input &&
                (model.mixes[line].role != MixRole::manual)) {
                const auto& mix = model.mixes[line];
                detail::indexed_label(display, 6, y, "CH", mix.destination, ink);
                display.small_text(31, y + 2, detail::tank_label(mix.role), ink);
                display.text(104, y, active ? "ON" : "OFF", ink);
                continue;
            }
            const auto destination =
                input ? model.inputs[line].destination : model.mixes[line].destination;
            const auto source =
                resolve_source(input ? model.inputs[line].source : model.mixes[line].source,
                               analog_sources_, switch_sources_);
            detail::indexed_label(display, 6, y, input ? "I" : "CH", destination, ink);
            detail::draw_source(display, 31, y, source, ink, switch_names_);
            const auto condition =
                input ? model.inputs[line].condition : model.mixes[line].condition;
            const int extra = detail::extra_field(page_, field);
            if (extra == 0) {
                const auto shown = editing_ && (line == selected)
                                       ? static_cast<std::size_t>(pending_destination_)
                                       : destination;
                detail::indexed_label(display, 98, y, input ? "I" : "CH", shown, ink);
            } else if (extra == 1) {
                if (condition.enabled()) {
                    detail::ConditionLabelBuffer buffer{};
                    display.text(98, y, detail::condition_label(condition, buffer, switch_names_),
                                 ink);
                } else {
                    display.text(104, y, "OFF", ink);
                }
            } else if (field == 0) {
                detail::draw_source(display, 98, y, source, ink, switch_names_);
            } else if (input) {
                const auto& item = model.inputs[line];
                switch (field) {
                case 1:
                    display.number(right, y, item.weight_percent.value(), ink);
                    break;
                case 2:
                    display.number(right, y, item.expo_percent.value(), ink);
                    break;
                case 3:
                    display.number(right, y, item.offset_percent.value(), ink);
                    break;
                case 4:
                    detail::draw_trim(display, y, item.trim, ink);
                    break;
                case 5:
                    display.text(98, y,
                                 item.side == InputSide::both       ? "BOTH"
                                 : item.side == InputSide::negative ? "NEG"
                                                                    : "POS",
                                 ink);
                    break;
                case 6:
                    display.text(104, y, source.inverted ? "YES" : "NO", ink);
                    break;
                case detail::input_curve_field:
                    if (item.curve == 0) {
                        display.text(104, y, "OFF", ink);
                    } else {
                        detail::indexed_label(display, 110, y, "C", item.curve - 1U, ink);
                    }
                    break;
                }
            } else {
                const auto& item = model.mixes[line];
                switch (field) {
                case 1:
                    display.number(right, y, item.weight_percent.value(), ink);
                    break;
                case 2:
                    display.number(right, y, item.offset_percent.value(), ink);
                    break;
                case 3:
                    display.text(98, y,
                                 item.multiplex == Multiplex::add        ? "ADD"
                                 : item.multiplex == Multiplex::multiply ? "MUL"
                                                                         : "REPL",
                                 ink);
                    break;
                case 4:
                    display.text(104, y, item.carry_trim ? "YES" : "NO", ink);
                    break;
                case 5:
                    display.text(104, y, source.inverted ? "YES" : "NO", ink);
                    break;
                case detail::mix_curve_field:
                    if (item.curve == 0) {
                        display.text(104, y, "OFF", ink);
                    } else {
                        detail::indexed_label(display, 110, y, "C", item.curve - 1U, ink);
                    }
                    break;
                }
            }
        } else {
            detail::indexed_label(display, 1, y, "CH", line, ink);
            const auto& output = model.outputs[line];
            if (field == 3) {
                display.text(104, y, output.reversed ? "YES" : "NO", ink);
            } else {
                display.number(right, y,
                               detail::to_percent(field == 0   ? output.minimum_permille.value()
                                                  : field == 1 ? output.maximum_permille.value()
                                                               : output.subtrim_permille.value(),
                                                  1000),
                               ink);
            }
        }
    }
    if (row_count(model) == 0) {
        display.text(1, 20, "NO LINES");
    }
    if (notice_) {
        display.small_text(1, 41, notice_);
    }
}

constexpr Model simulator_model() noexcept {
    Model model{};
    model.inputs.resize<8>();
    model.mixes.resize<8>();
    for (std::uint8_t i{0}; i < 8; ++i) {
        model.inputs[i].destination = i;
        model.inputs[i].source.index = i;
        model.mixes[i].destination = i;
        model.mixes[i].source.index = i;
    }
    model.inputs[0].expo_percent = ExpoPercent::constant<30>();
    model.inputs[1].expo_percent = ExpoPercent::constant<30>();
    model.inputs[6].source = {SourceKind::switch_position, 0, false};
    model.inputs[7].source = {SourceKind::maximum, 0, false};
    return model;
}

constexpr Controls simulator_controls() noexcept {
    Controls controls{};
    controls.analogs[2] = -resolution;
    return controls;
}

constexpr ControlSetup simulator_setup() noexcept {
    ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    return setup;
}

constexpr RawControls simulator_raw_controls() noexcept {
    RawControls raw{};
    raw.analogs.fill(2048);
    raw.analogs[2] = 0;
    return raw;
}

} // namespace coretx::ui

#include "coretx/ui/detail/calibration_ui_impl.hpp"
