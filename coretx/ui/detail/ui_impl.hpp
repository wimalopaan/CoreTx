// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/ui/detail/font_6x10.hpp"
#include "coretx/ui/detail/micro_font.hpp"
#include "coretx/ui/translation.hpp"
#include "coretx/ui/ui.hpp"

#include <algorithm>
#include <type_traits>

namespace coretx::ui {
namespace detail {

inline constexpr int header_height = 16;
inline constexpr int footer_y = 48;
inline constexpr int row_height = 10;
inline constexpr std::size_t visible_rows = 3;
inline constexpr int header_split = 56;

template <typename Value>
[[nodiscard]] constexpr const char *set_bounded(Value &target, const int value) noexcept {
    return target.try_set(value) ? nullptr : "VALUE OUT OF RANGE";
}

constexpr int touch_zone(const int x, const int y) noexcept {
    return y < header_height ? x < header_split ? 0 : 1
           : y >= footer_y   ? 2 + x / 32
                             : 6 + (y - header_height) / row_height;
}

inline constexpr std::array<std::string_view, analog_count> analog_names{
    "RH",  "RV",  "LV",  "LH",  "VRA", "VRB", "SA",  "SB",  "SC",  "SD",  "VRC",
    "VRD", "VRE", "VRF", "VRG", "A16", "VRH", "VRI", "VRJ", "VRK", "VRL", "VRM"};
inline constexpr std::array<std::string_view, 10> input_fields{
    "SOURCE", "WEIGHT %", "EXPO %", "OFFSET %", "TRIM",
    "SIDE",   "INVERT",   "TARGET", "SWITCH",   "CURVE"};
inline constexpr std::array<std::string_view, 9> mix_fields{
    "SOURCE", "WEIGHT %", "OFFSET %", "MODE", "TRIM", "INVERT", "TARGET", "SWITCH", "CURVE"};
inline constexpr std::uint8_t input_curve_field = 9;
inline constexpr std::uint8_t mix_curve_field = 8;
inline constexpr std::array<std::string_view, 2> curve_fields{"X %", "Y %"};
#if CORETX_MODUL_TANKMIX
inline constexpr std::array<std::string_view, 11> tank_fields{
    "ENABLED", "DRIVE",     "STEERING",  "LEFT CH", "RIGHT CH", "STEER %",
    "HYST %",  "STEER REV", "3RD MOTOR", "3RD CH",  "3RD CURVE"};
#endif
inline constexpr std::array<std::string_view, 4> output_fields{"MIN %", "MAX %", "SUB %",
                                                               "REVERSE"};
inline constexpr std::array<std::string_view, 3> monitor_fields{"INPUT", "MIX", "OUTPUT"};
inline constexpr std::array<std::string_view, 5> action_names{"ADD", "DUPLICATE", "DELETE",
                                                              "MOVE UP", "MOVE DOWN"};

constexpr int extra_field(const Page &page, const std::uint8_t field) noexcept {
    // 0 target, 1 switch condition.
    return (page == Page::inputs) && (field >= 7) && (field <= 8)  ? static_cast<int>(field) - 7
           : (page == Page::mixes) && (field >= 6) && (field <= 7) ? static_cast<int>(field) - 6
                                                                   : -1;
}

struct ActionResult {
    std::size_t selected{};
    const char *error{};
};

#if CORETX_MODUL_TANKMIX
constexpr const char *tank_error_message(const ErrorCode error) noexcept {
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

constexpr int tank_value(const TankMixer &tank, const std::size_t row) noexcept {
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
#endif

template <typename Line, std::size_t Capacity>
constexpr ActionResult retarget(FixedVector<Line, Capacity> &lines, const std::size_t selected,
                                const int destination) noexcept {
    const auto count = lines.size();
    if constexpr (CORETX_MODUL_TANKMIX && std::is_same_v<Line, MixLine>) {
        if (lines[selected].role != MixRole::manual)
            return {selected, "TANK READ ONLY"};
        for (const auto &line : lines)
            if ((line.role != MixRole::manual) && (line.destination == destination))
                return {selected, "TANK CHANNEL"};
    }
    if (lines[selected].destination == destination) {
        return {selected, nullptr};
    }
    auto line = lines[selected];
    line.destination = static_cast<std::uint8_t>(destination);
    for (auto i = selected; (i + 1) < count; ++i) {
        lines[i] = lines[i + 1];
    }
    std::size_t insertion{};
    while (((insertion + 1) < count) && (lines[insertion].destination <= destination)) {
        ++insertion;
    }
    for (auto i = count - 1; i > insertion; --i) {
        lines[i] = lines[i - 1];
    }
    lines[insertion] = line;
    return {insertion, nullptr};
}

template <typename Line, std::size_t Capacity>
constexpr ActionResult edit_lines(FixedVector<Line, Capacity> &lines, const std::size_t selected,
                                  const LineAction &action) noexcept {
    const auto count = lines.size();
    if constexpr (CORETX_MODUL_TANKMIX && std::is_same_v<Line, MixLine>) {
        if ((count != 0) && (lines[selected].role != MixRole::manual) &&
            (action != LineAction::add))
            return {selected, "TANK READ ONLY"};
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
            line.weight_percent = {};
            if constexpr (std::is_same_v<Line, InputLine>) {
                line.trim = TrimSource::none;
            }
            line.destination = count == 0 ? 0 : lines[selected].destination;
            if constexpr (CORETX_MODUL_TANKMIX && std::is_same_v<Line, MixLine>) {
                if ((count != 0) && (lines[selected].role != MixRole::manual)) {
                    std::size_t destination{};
                    for (; destination < channel_count; ++destination) {
                        bool reserved{};
                        for (const auto &existing : lines)
                            reserved = reserved || ((existing.role != MixRole::manual) &&
                                                    (existing.destination == destination));
                        if (!reserved)
                            break;
                    }
                    if (destination == channel_count)
                        return {selected, "NO FREE CHANNEL"};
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

constexpr std::size_t page_index(const Page &page) noexcept {
    return static_cast<std::size_t>(page);
}

constexpr int field_count(const Page &page) noexcept {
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
#if CORETX_MODUL_TANKMIX
    case Page::tank:
        return 1;
#endif
    case Page::controls:
        return 0;
    }
    return 0;
}

// Choices: analogs, switches/trim rockers, M11..M48, MAX, then inputs.
inline constexpr int source_switch_choices =
    static_cast<int>(switch_count + multiswitch_switch_count);
inline constexpr int source_choices = static_cast<int>(analog_count) + source_switch_choices + 1;

constexpr int source_choice(const Source &source, const bool allow_inputs) noexcept {
    switch (source.kind) {
    case SourceKind::analog:
        return source.index;
    case SourceKind::switch_position:
        return static_cast<int>(analog_count) +
               (multiswitch_index(source.index)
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
        if (choice >= static_cast<int>(switch_count))
            choice += static_cast<int>(logical_switch_count);
        return {SourceKind::switch_position, static_cast<std::uint8_t>(choice), inverted};
    }
    if (choice == source_switch_choices) {
        return {SourceKind::maximum, 0, inverted};
    }
    return {SourceKind::input, static_cast<std::uint8_t>(choice - source_switch_choices - 1),
            inverted};
}

constexpr void indexed_label(Framebuffer &display, const int x, const int y,
                             const std::string_view &prefix, const std::size_t index,
                             const bool ink) noexcept {
    display.text(x, y, prefix, ink);
    const int right =
        x + (static_cast<int>(prefix.size()) + (index >= 9 ? 2 : 1)) * display.character_width();
    display.number(right, y, static_cast<std::int32_t>(index + 1), ink);
}

constexpr void activity_marker(Framebuffer &display, const int y, const bool active,
                               const bool ink) noexcept {
    display.rectangle(0, y + 2, 4, 5, ink);
    if (!active)
        display.rectangle(1, y + 3, 2, 3, !ink);
}

// Switch sources need the board's names; without them they are shown as "?".
constexpr void draw_source(Framebuffer &display, const int x, const int y, const Source &source,
                           const bool ink, const SwitchNames *const names) noexcept {
    switch (source.kind) {
    case SourceKind::analog:
        display.text(x, y, source.index < analog_count ? analog_names[source.index] : "?", ink);
        break;
    case SourceKind::input:
        indexed_label(display, x, y, "I", source.index, ink);
        break;
    case SourceKind::switch_position: {
        if (logical_index(source.index))
            indexed_label(display, x, y, "L", source.index - switch_count, ink);
        else if (multiswitch_index(source.index)) {
            const auto index = source.index - multiswitch_switch_base;
            const char label[]{'M', static_cast<char>('1' + index / multiswitch_function_count),
                               static_cast<char>('1' + index % multiswitch_function_count)};
            display.text(x, y, {label, sizeof(label)}, ink);
        } else
            display.text(
                x, y, names && (source.index < switch_count) ? (*names)[source.index] : "?", ink);
        break;
    }
    case SourceKind::maximum:
        display.text(x, y, "MAX", ink);
        break;
    }
}

constexpr void control_label(Framebuffer &display, const int y, const std::size_t index,
                             const bool ink, const std::size_t analogs,
                             const SwitchNames *const names) noexcept {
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

#ifdef CORETX_WEB_INPUT_HELP
inline std::string source_name(const Source &source, const SwitchNames *names) {
    switch (source.kind) {
    case SourceKind::analog:
        return std::string{analog_names[source.index]};
    case SourceKind::input:
        return "I" + std::to_string(source.index + 1);
    case SourceKind::maximum:
        return "MAX";
    case SourceKind::switch_position:
        if (logical_index(source.index))
            return "L" + std::to_string(source.index - switch_count + 1);
        if (multiswitch_index(source.index)) {
            const auto index = source.index - multiswitch_switch_base;
            return "M" + std::to_string(index / multiswitch_function_count + 1) +
                   std::to_string(index % multiswitch_function_count + 1);
        }
        return names ? std::string{(*names)[source.index]} : "?";
    }
    return "?";
}

inline void condition_options(ValueInput &field, const SwitchChoices &choices,
                              const std::size_t count, const SwitchNames *names,
                              const bool allow_off = true) {
    const int limit = static_cast<int>(count) * condition_positions;
    for (int value = -limit; value <= limit; ++value) {
        if (value == 0) {
            if (allow_off)
                field.options.push_back({0, "--"});
        } else {
            const auto condition = select_condition(value);
            if (condition_available(condition, choices)) {
                std::array<char, 6> label{};
                field.options.push_back(
                    {value, std::string{condition_label(condition, label, names)}});
            }
        }
    }
}
#endif

constexpr void bar(Framebuffer &display, const int y, const std::int32_t value, const int range,
                   const bool ink) noexcept {
    constexpr int center = 52;
    const int amount =
        static_cast<int>(std::clamp<std::int32_t>(value, -range, range) * 20 / range);
    display.rectangle(center, y + 1, 1, 5, ink);
    display.rectangle(amount < 0 ? center + amount : center, y + 2,
                      amount < 0 ? -amount + 1 : amount + 1, 3, ink);
}

constexpr void draw_trim(Framebuffer &display, const int y, const TrimSource &source,
                         const bool ink) noexcept {
    if (source == TrimSource::automatic) {
        display.text(98, y, "AUTO", ink);
    } else if (source == TrimSource::none) {
        display.text(98, y, "NONE", ink);
    } else {
        draw_source(display, 98, y,
                    {SourceKind::analog,
                     static_cast<std::uint8_t>(static_cast<unsigned>(source) -
                                               static_cast<unsigned>(TrimSource::stick1))},
                    ink, nullptr);
    }
}

} // namespace detail

constexpr void Framebuffer::clip_page(const std::uint8_t page) noexcept {
    clipped_page_ = std::min<std::uint8_t>(page, height / 8 - 1);
}

constexpr void Framebuffer::clear() noexcept {
    if (clipped_page_ == (height / 8))
        pixels_.fill(0);
    else
        std::fill_n(pixels_.begin() + static_cast<std::ptrdiff_t>(clipped_page_) * width, width, 0);
}

constexpr void Framebuffer::pixel(const int x, const int y, const bool ink) noexcept {
    if ((x < 0) || (y < 0) || (x >= width) || (y >= height)) {
        return;
    }
    if ((clipped_page_ != (height / 8)) && ((y / 8) != clipped_page_))
        return;
    auto &byte = pixels_[static_cast<std::size_t>(x + (y / 8) * width)];
    const auto mask = static_cast<std::uint8_t>(1U << (y % 8));
    byte = ink ? static_cast<std::uint8_t>(byte | mask)
               : static_cast<std::uint8_t>(byte & static_cast<std::uint8_t>(~mask));
}

constexpr bool Framebuffer::pixel_at(const int x, const int y) const noexcept {
    if ((x < 0) || (y < 0) || (x >= width) || (y >= height)) {
        return false;
    }
    return (pixels_[static_cast<std::size_t>(x + (y / 8) * width)] & (1U << (y % 8))) != 0;
}

constexpr void Framebuffer::rectangle(const int x, const int y, const int w, const int h,
                                      const bool ink) noexcept {
    fill(x, y, w, h, ink ? Fill::set : Fill::clear);
}

constexpr void Framebuffer::invert(const int x, const int y, const int w, const int h) noexcept {
    fill(x, y, w, h, Fill::invert);
}

constexpr void Framebuffer::fill(const int x, const int y, const int w, const int h,
                                 const Fill mode) noexcept {
    if ((w <= 0) || (h <= 0) || (x >= width) || (y >= height))
        return;
    const int left = std::max(x, 0);
    const int clip_top = clipped_page_ == (height / 8) ? 0 : clipped_page_ * 8;
    const int clip_bottom = clipped_page_ == (height / 8) ? height : clip_top + 8;
    const int top = std::max(y, clip_top);
    const int right = x >= (width - w) ? width : x + w;
    const int bottom = std::min(y >= (height - h) ? height : y + h, clip_bottom);
    if ((right <= left) || (bottom <= top))
        return;
    for (int page = top / 8; page <= ((bottom - 1) / 8); ++page) {
        const auto first = static_cast<unsigned>(std::max(top - page * 8, 0));
        const auto last = static_cast<unsigned>(std::min(bottom - page * 8, 8));
        const auto mask = static_cast<std::uint8_t>((0xFFU << first) & (0xFFU >> (8U - last)));
        for (int column = left; column < right; ++column) {
            auto &byte = pixels_[static_cast<std::size_t>(page * width + column)];
            byte = mode == Fill::set     ? static_cast<std::uint8_t>(byte | mask)
                   : mode == Fill::clear ? static_cast<std::uint8_t>(byte & ~mask)
                                         : static_cast<std::uint8_t>(byte ^ mask);
        }
    }
}

constexpr void Framebuffer::text(int x, const int y, const std::string_view &value,
                                 const bool ink) noexcept {
    if ((y <= -(compact_ ? 6 : 9)) || (y >= height))
        return;
    if ((clipped_page_ != (height / 8)) &&
        ((y >= ((clipped_page_ + 1) * 8)) || (y <= (clipped_page_ * 8 - (compact_ ? 6 : 9)))))
        return;
    const auto page = static_cast<std::size_t>(std::max(y, 0) / 8);
    const auto shift = static_cast<unsigned>(std::max(y, 0) % 8);
    const auto clipped = static_cast<unsigned>(std::max(-y, 0));
    const auto paint = [&](const auto &columns) constexpr noexcept {
        for (int column = 0; column < static_cast<int>(columns.size()); ++column) {
            if (((x + column) < 0) || ((x + column) >= width))
                continue;
            const auto bits = static_cast<std::uint16_t>(
                (columns[static_cast<std::size_t>(column)] >> clipped) << shift);
            if (bits == 0)
                continue;
            const auto offset = page * width + static_cast<std::size_t>(x + column);
            const auto low = static_cast<std::uint8_t>(bits);
            if ((clipped_page_ == (height / 8)) || (page == clipped_page_))
                pixels_[offset] = ink ? static_cast<std::uint8_t>(pixels_[offset] | low)
                                      : static_cast<std::uint8_t>(pixels_[offset] & ~low);
            const auto high = static_cast<std::uint8_t>(bits >> 8);
            if ((high != 0) && ((page + 1) < (height / 8)) &&
                ((clipped_page_ == (height / 8)) || ((page + 1) == clipped_page_)))
                pixels_[offset + width] =
                    ink ? static_cast<std::uint8_t>(pixels_[offset + width] | high)
                        : static_cast<std::uint8_t>(pixels_[offset + width] & ~high);
        }
    };
    for (const char ch : value) {
        if (x >= width)
            break;
        if (compact_)
            paint(detail::micro_glyph(ch));
        else
            paint(detail::glyph_columns(ch));
        x += character_width();
    }
}

constexpr void Framebuffer::number(const int right, const int y, const std::int32_t value,
                                   const bool ink) noexcept {
    const auto magnitude =
        value < 0 ? 0U - static_cast<std::uint32_t>(value) : static_cast<std::uint32_t>(value);
    render_number(right, y, magnitude, value < 0, ink);
}

constexpr void Framebuffer::unsigned_number(const int right, const int y, const std::uint32_t value,
                                            const bool ink) noexcept {
    render_number(right, y, value, false, ink);
}

constexpr void Framebuffer::render_number(const int right, const int y, std::uint32_t magnitude,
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

constexpr std::size_t ModelEditor::row_count(const Model &model) const noexcept {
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
#if CORETX_MODUL_TANKMIX
    case Page::tank:
        return detail::tank_fields.size();
#endif
    }
    return 0;
}

constexpr std::size_t ModelEditor::row(const Model &model) const noexcept {
    const auto count = row_count(model);
    return count == 0 ? 0 : std::min<std::size_t>(rows_[detail::page_index(page_)], count - 1);
}

constexpr std::size_t ModelEditor::first_row(const Model &model) const noexcept {
    const auto count = row_count(model);
    return std::min<std::size_t>(first_rows_[detail::page_index(page_)],
                                 count > detail::visible_rows ? count - detail::visible_rows : 0);
}

constexpr void ModelEditor::reveal_row(const Model &model) noexcept {
    auto first = first_row(model);
    const auto selected = row(model);
    if (selected < first) {
        first = selected;
    } else if (selected >= (first + detail::visible_rows)) {
        first = selected - detail::visible_rows + 1;
    }
    first_rows_[detail::page_index(page_)] = static_cast<std::uint8_t>(first);
}

constexpr int ModelEditor::value(const Model &model, const std::uint8_t field) const noexcept {
    const auto selected = row(model);
#if CORETX_MODUL_TANKMIX
    if (page_ == Page::tank)
        return detail::tank_value(editing_ ? tank_draft_ : model.tank, selected);
#endif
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
        const auto &line = model.inputs[selected];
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
        const auto &line = model.mixes[selected];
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
        const auto &output = model.outputs[selected];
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
        const auto &curve = model.curves[curve_slot_];
        return field == 1      ? curve.y[selected]
               : selected == 0 ? -100
               : selected == 4 ? 100
                               : curve.x[selected - 1];
    }
    return 0;
}

constexpr void ModelEditor::set_value(Model &model, const int value) noexcept {
    const auto selected = row(model);
    if (managed_mix(model)) {
        notice_ = "TANK READ ONLY";
        return;
    }
#if CORETX_MODUL_TANKMIX
    if (page_ == Page::tank) {
        switch (selected) {
        case 0:
            tank_draft_.enabled = value != 0;
            break;
        case 1:
            tank_draft_.drive_input = static_cast<std::uint8_t>(value);
            break;
        case 2:
            tank_draft_.steering_input = static_cast<std::uint8_t>(value);
            break;
        case 3:
            tank_draft_.left_channel = static_cast<std::uint8_t>(value);
            break;
        case 4:
            tank_draft_.right_channel = static_cast<std::uint8_t>(value);
            break;
        case 5:
            tank_draft_.steering_percent = static_cast<std::uint8_t>(value);
            break;
        case 6:
            tank_draft_.hysteresis_percent = static_cast<std::uint8_t>(value);
            break;
        case 7:
            tank_draft_.reverse_steering = value != 0;
            break;
        case 8:
            tank_draft_.third_motor = value != 0;
            break;
        case 9:
            tank_draft_.third_channel = static_cast<std::uint8_t>(value);
            break;
        }
        return;
    }
#endif
    const auto field = fields_[detail::page_index(page_)];
    const int extra = detail::extra_field(page_, field);
    if (extra >= 0) {
        auto &condition = page_ == Page::inputs ? model.inputs[selected].condition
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
        auto &line = model.inputs[selected];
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
        auto &line = model.mixes[selected];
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
        auto &output = model.outputs[selected];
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
        auto &curve = model.curves[curve_slot_];
        if (field == 1)
            curve.y[selected] = static_cast<std::int8_t>(value);
        else if ((selected > 0) && (selected < 4))
            curve.x[selected - 1] = static_cast<std::int8_t>(value);
    }
}

constexpr ModelEditor::FieldRange ModelEditor::field_range(const Model &model,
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
        const auto &output = model.outputs[row(model)];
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
            if ((point == 0) || (point == 4))
                return {value(model), value(model), 1};
            const auto &curve = model.curves[curve_slot_];
            minimum = point == 1 ? -99 : curve.x[point - 2] + 1;
            maximum = point == 3 ? 99 : curve.x[point] - 1;
        }
    }
#if CORETX_MODUL_TANKMIX
    else if (page_ == Page::tank) {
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
#endif
    return {minimum, maximum, step};
}

constexpr bool ModelEditor::source_available(const Source &source,
                                             const Model &model) const noexcept {
    const auto choices = switch_choices(model);
    return source.kind == SourceKind::analog ? (analog_sources_ & (1U << source.index)) != 0
           : source.kind == SourceKind::switch_position
               ? (source.index < switch_count ? (choices.switches & (1U << source.index)) != 0
                  : multiswitch_index(source.index)
                      ? (choices.multiswitch & (1U << (source.index - multiswitch_switch_base))) !=
                            0
                      : false)
               : true;
}

#ifdef CORETX_WEB_INPUT_HELP
inline bool ModelEditor::select_field(const Model &model, const std::size_t selected,
                                      const std::uint8_t field) {
    if (editing_ || selected >= row_count(model) || field >= detail::field_count(page_))
        return false;
    rows_[detail::page_index(page_)] = static_cast<std::uint8_t>(selected);
    fields_[detail::page_index(page_)] = field;
    return true;
}

inline ValueInput ModelEditor::value_input(const Model &model, const bool include_readonly) const {
    if (dialog_ != Dialog::none || (managed_mix(model) && !include_readonly) ||
        (page_ != Page::inputs && page_ != Page::mixes && page_ != Page::outputs
#if CORETX_MODUL_TANKMIX
         && page_ != Page::tank
#endif
         ) ||
        row_count(model) == 0)
        return {};
    const auto selected = row(model);
    const auto field = selected_field();
#if CORETX_MODUL_TANKMIX
    if (page_ == Page::tank && selected == 10)
        return {};
#endif
    ValueInput result{};
    result.id = 0x200000U + (static_cast<std::uint32_t>(page_) << 12) +
                static_cast<std::uint32_t>(selected) * 16U + field + (editing_ ? 0x10000U : 0U);
    const auto range = field_range(model, false);
    result.value = value(model);
    result.minimum = range.minimum;
    result.maximum = range.maximum;
    result.step = range.step;
    result.kind = InputKind::choice;
    const auto extra = detail::extra_field(page_, field);
    if (extra == 1) {
        detail::condition_options(result, switch_choices(model), condition_count, switch_names_);
    } else if (line_page() && field == 0) {
        for (int i = range.minimum; i <= range.maximum; ++i) {
            const auto source = detail::select_source(i, false);
            if (source_available(source, model))
                result.options.push_back({i, detail::source_name(source, switch_names_)});
        }
    } else if (extra == 0) {
        for (int i = range.minimum; i <= range.maximum; ++i)
            result.options.push_back(
                {i, (page_ == Page::inputs ? "I" : "CH") + std::to_string(i + 1)});
    } else if ((page_ == Page::inputs && field >= 1 && field <= 3) ||
               (page_ == Page::mixes && (field == 1 || field == 2)) ||
               (page_ == Page::outputs && field < 3)) {
        result.kind = InputKind::number;
        result.unit = "%";
        if (page_ == Page::outputs) {
            result.value = detail::to_percent(value(model), 1000);
            // A legacy fractional limit may lie just outside the whole-percent range.
            result.minimum = std::min(result.minimum, result.value);
            result.maximum = std::max(result.maximum, result.value);
        }
    } else if ((page_ == Page::inputs && field == 6) ||
               (page_ == Page::mixes && (field == 4 || field == 5)) ||
               (page_ == Page::outputs && field == 3)) {
        result.kind = InputKind::toggle;
    } else if (page_ == Page::inputs && field == 4) {
        result.options = {{0, "AUTO"}, {1, "OFF"}};
        for (int i = 2; i <= range.maximum; ++i)
            result.options.push_back(
                {i, std::string{detail::analog_names[static_cast<std::size_t>(i - 2)]}});
    } else if (page_ == Page::inputs && field == 5) {
        result.options = {{0, "+/-"}, {1, "-"}, {2, "+"}};
    } else if (page_ == Page::mixes && field == 3) {
        result.options = {{0, "+="}, {1, "*="}, {2, ":="}};
    } else if ((page_ == Page::inputs && field == detail::input_curve_field) ||
               (page_ == Page::mixes && field == detail::mix_curve_field)) {
        result.options.push_back({0, "--"});
        for (int i = 1; i <= range.maximum; ++i)
            result.options.push_back({i, "C" + std::to_string(i)});
    }
#if CORETX_MODUL_TANKMIX
    else if (page_ == Page::tank) {
        if (selected == 0 || selected == 7 || selected == 8)
            result.kind = InputKind::toggle;
        else if (selected == 5 || selected == 6) {
            result.kind = InputKind::number;
            result.unit = "%";
        } else
            for (int i = range.minimum; i <= range.maximum; ++i)
                result.options.push_back({i, (selected <= 2 ? "I" : "CH") + std::to_string(i + 1)});
    }
#endif
    return result;
}

inline const char *ModelEditor::submit_value(Model &model, const std::int64_t candidate) {
    if (!value_input(model).accepts(candidate))
        return "VALUE OUT OF RANGE";
    notice_ = nullptr;
    if (!editing_)
        begin_edit(model);
    if (!editing_)
        return notice_ ? notice_ : "READ ONLY";
    if ((page_ == Page::outputs) && (selected_field() < 3)) {
        if (candidate != detail::to_percent(value(model), 1000))
            set_value(model, detail::from_percent(static_cast<int>(candidate), 1000));
    } else
        set_value(model, static_cast<int>(candidate));
    if (notice_)
        return notice_;
    commit_edit(model);
    return notice_;
}
#endif

constexpr void ModelEditor::change(Model &model, const int direction, const bool coarse) noexcept {
    const auto field = selected_field();
    if (detail::extra_field(page_, field) == 1) {
        const auto current = value(model);
        const auto next =
            detail::step_condition(current, direction, switch_choices(model), condition_count);
        if (next != current)
            set_value(model, next);
        return;
    }
    const auto [minimum, maximum, step] = field_range(model, coarse);
    if ((page_ == Page::outputs) && (field < 3)) {
        if (minimum > maximum)
            return;
        const auto current = value(model);
        const auto percent = detail::to_percent(current, 1000);
        const auto next = std::clamp(percent + direction * step, minimum, maximum);
        const auto raw = detail::from_percent(next, 1000);
        if ((next != percent) && ((raw - current) * direction > 0))
            set_value(model, raw);
        return;
    }
    int next = std::clamp(value(model) + direction * step, minimum, maximum);
    if (line_page() && (field == 0)) {
        for (;;) {
            const auto source = detail::select_source(next, false);
            if (source_available(source, model))
                break;
            next += direction;
            if ((next < minimum) || (next > maximum))
                return;
        }
    }
    set_value(model, next);
}

constexpr detail::SwitchChoices ModelEditor::switch_choices(const Model &model) const noexcept {
    detail::SwitchChoices choices{switch_sources_, six_position_sources_, three_position_sources_,
                                  multiswitch_sources_, 0};
    for (std::size_t i = 0; i < logical_switch_count; ++i)
        if (model.logical_switches[i].function != LogicalFunction::disabled)
            choices.logical |= static_cast<std::uint8_t>(1U << i);
    return choices;
}

constexpr bool ModelEditor::line_page() const noexcept {
    return (page_ == Page::inputs) || (page_ == Page::mixes);
}

constexpr void ModelEditor::begin_edit(const Model &model) noexcept {
#if CORETX_MODUL_TANKMIX
    if ((page_ == Page::tank) && (row(model) == 10)) {
        if (model.tank.third_curve != 0)
            open_curve(static_cast<std::uint8_t>(model.tank.third_curve - 1));
        else
            notice_ = "ENABLE 3RD MOTOR FIRST";
        return;
    }
#endif
    if (managed_mix(model)) {
        notice_ = "TANK READ ONLY";
        return;
    }
    if ((line_page() || (page_ == Page::curves)) && !validate(model)) {
        if (line_page())
            dialog_ = Dialog::actions;
        notice_ = "INVALID MODEL";
        return;
    }
#if CORETX_MODUL_TANKMIX
    if (page_ == Page::tank)
        tank_draft_ = model.tank;
#endif
    if ((page_ == Page::curves) && (selected_field() == 0) &&
        ((row(model) == 0) || (row(model) == 4)))
        return;
    saved_value_ = value(model);
    pending_destination_ = saved_value_;
    if (line_page()) {
        saved_condition_ = page_ == Page::inputs ? model.inputs[row(model)].condition
                                                 : model.mixes[row(model)].condition;
    }
    editing_ = true;
}

constexpr void ModelEditor::cancel_edit(Model &model) noexcept {
#if CORETX_MODUL_TANKMIX
    if (page_ == Page::tank) {
        editing_ = false;
        notice_ = nullptr;
        return;
    }
#endif
    set_value(model, saved_value_);
    if (line_page()) {
        auto &condition = page_ == Page::inputs ? model.inputs[row(model)].condition
                                                : model.mixes[row(model)].condition;
        condition = saved_condition_;
    }
    editing_ = false;
}

constexpr void ModelEditor::commit_edit(Model &model) noexcept {
#if CORETX_MODUL_TANKMIX
    if (page_ == Page::tank) {
        const bool changed = tank_draft_ != model.tank;
        const auto status = configure_tank(model, tank_draft_);
        notice_ = status ? nullptr : detail::tank_error_message(status.code);
        if (!status)
            return;
        model_changed_ = model_changed_ || changed;
        editing_ = false;
        return;
    }
#endif
    if (detail::extra_field(page_, fields_[detail::page_index(page_)]) == 0) {
        const auto selected = row(model);
        const auto next = page_ == Page::inputs
                              ? detail::retarget(model.inputs, selected, pending_destination_)
                              : detail::retarget(model.mixes, selected, pending_destination_);
        notice_ = next.error;
        if (notice_)
            return;
        rows_[detail::page_index(page_)] = static_cast<std::uint8_t>(next.selected);
    }
    model_changed_ = model_changed_ || (value(model) != saved_value_);
    editing_ = false;
    reveal_row(model);
}

constexpr void ModelEditor::perform_action(Model &model) noexcept {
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

constexpr void ModelEditor::adjust_control(Controls &controls, const int direction,
                                           const bool coarse) noexcept {
    const auto selected = static_cast<std::size_t>(rows_[0]);
    const auto analogs = control_analog_count();
    if (selected < analogs) {
        const int step = coarse ? 128 : 16;
        controls.analogs[selected] = static_cast<std::int16_t>(
            std::clamp(controls.analogs[selected] + direction * step, -1024, 1024));
    } else if (selected < (analogs + switch_count)) {
        auto &position = controls.switches[selected - analogs];
        position =
            static_cast<SwitchPosition>(std::clamp(static_cast<int>(position) + direction, -1, 1));
    } else {
        auto &trim = controls.trims[selected - analogs - switch_count];
        notice_ =
            detail::set_bounded(trim, std::clamp<int>(trim.value() + direction * (coarse ? 8 : 1),
                                                      TrimSteps::minimum, TrimSteps::maximum));
    }
}

constexpr void ModelEditor::handle(const Key &key, Model &model, Controls &controls,
                                   const bool coarse) noexcept {
    handle_key(key, model, &controls, coarse);
}

constexpr void ModelEditor::handle(const Key &key, Model &model, const bool coarse) noexcept {
    handle_key(key, model, nullptr, coarse);
}

constexpr void ModelEditor::handle_key(const Key &key, Model &model, Controls *const controls,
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
            if (controls != nullptr)
                adjust_control(*controls, direction, coarse);
        } else {
            const int fields = detail::field_count(page_);
            fields_[index] =
                static_cast<std::uint8_t>((fields_[index] + direction + fields) % fields);
            rows_[index] = static_cast<std::uint8_t>(row(model));
        }
    } else if (key == Key::enter) {
        if (page_ == Page::controls) {
            const auto selected = row(model);
            const auto analogs = control_analog_count();
            if (controls != nullptr) {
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
constexpr void ModelEditor::handle_pointer(Editor &editor, const PointerEvent &event, Model &model,
                                           State &controls, const bool coarse,
                                           Context &...context) noexcept {
    const auto dispatch = [&](const Key &key, const bool large = false) constexpr {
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
    if ((dx <= -4) || (dx >= 4) || (dy <= -4) || (dy >= 4))
        pointer_dragged_ = true;
    if ((page_ == Page::curves) && (pointer_y_ >= detail::header_height) &&
        (pointer_y_ < detail::footer_y)) {
        if ((event.kind == PointerKind::release) && !pointer_dragged_ && !editing_ &&
            (event.x < 70) && (event.y >= 17) && (event.y < 47)) {
            rows_[detail::page_index(page_)] = static_cast<std::uint8_t>((event.y - 17) / 6);
            fields_[detail::page_index(page_)] = event.x < 42 ? 0 : 1;
            dispatch(Key::enter);
        }
        if (event.kind == PointerKind::release)
            pointer_active_ = false;
        return;
    }
    if ((origin_zone < 6) && (detail::touch_zone(event.x, event.y) != origin_zone)) {
        pointer_active_ = false;
        return;
    }
    if (pointer_dragged_ && !editing_ && (dialog_ == Dialog::none) &&
        (pointer_y_ >= detail::header_height) && (pointer_y_ < detail::footer_y) &&
        (event.y >= detail::header_height) && (event.y < detail::footer_y)) {
        const int steps = (scroll_y_ - event.y) / detail::row_height;
        if (steps != 0) {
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

constexpr void ModelEditor::handle(const PointerEvent &event, Model &model, Controls &controls,
                                   const bool coarse) noexcept {
    handle_pointer(*this, event, model, controls, coarse);
}

constexpr void ModelEditor::render_curve(const Model &model, Framebuffer &display, const int top,
                                         const int height) const noexcept {
    if (!validate(model)) {
        display.small_text(0, top, "INVALID MODEL");
        return;
    }
    const auto &curve = model.curves[curve_slot_];
    const auto selected = row(model);
    const auto field = selected_field();
    const bool compact = display.character_width() == 4;
    display.compact(true);
    for (std::size_t point = 0; point < curve.y.size(); ++point) {
        const int y = top + static_cast<int>(point) * (height / 5);
        const int x = point == 0 ? -100 : point == 4 ? 100 : curve.x[point - 1];
        detail::indexed_label(display, 0, y, "P", point, true);
        for (int column = 0; column < 2; ++column) {
            const bool selected_cell = (point == selected) && (column == field);
            if (selected_cell)
                display.rectangle(16 + column * 26, y, 24, height / 5);
            display.number(38 + column * 26, y, column == 0 ? x : curve.y[point], !selected_cell);
        }
        if ((point == selected) && editing_)
            display.text(66, y, "*");
    }
    constexpr int left = 76;
    constexpr int width = 50;
    const auto graph_y = [&](const int value) constexpr {
        return top + (resolution - value) * (height - 1) / (2 * resolution);
    };
    for (int x = left; x <= left + width; x += 2)
        display.pixel(x, graph_y(0));
    for (int y = top; y < top + height; y += 2)
        display.pixel(left + width / 2, y);
    int previous = graph_y(evaluate_curve(curve, -resolution));
    for (int column = 0; column <= width; ++column) {
        const int input = -resolution + column * (2 * resolution) / width;
        const int current = graph_y(evaluate_curve(curve, input));
        for (int y = std::min(previous, current); y <= std::max(previous, current); ++y)
            display.pixel(left + column, y);
        previous = current;
    }
    for (std::size_t point = 0; point < curve.y.size(); ++point) {
        const int x = point == 0 ? -100 : point == 4 ? 100 : curve.x[point - 1];
        const int px = left + (x + 100) * width / 200;
        const int py = top + (100 - curve.y[point]) * (height - 1) / 200;
        const int marker_top = std::max(top, py - 1);
        display.rectangle(px - 1, marker_top, 3, std::min(top + height, py + 2) - marker_top);
    }
    display.compact(compact);
}

constexpr void ModelEditor::render(const Model &model, const Controls &controls,
                                   const Evaluation &evaluation,
                                   Framebuffer &display) const noexcept {
    display.clear();
    display.rectangle(0, 0, 128, detail::header_height);
    const auto index = detail::page_index(page_);
    const auto field = fields_[index];
    constexpr std::array<std::string_view, page_count> names{"CONTROLS",
                                                             "INPUT",
                                                             "MIXER",
                                                             "OUTPUT",
                                                             "MON",
                                                             "CURVES"
#if CORETX_MODUL_TANKMIX
                                                             ,
                                                             "TANK"
#endif
    };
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
#if CORETX_MODUL_TANKMIX
    case Page::tank:
        display.text(field_x, 4, evaluation.frame.tank_reverse ? "REV" : "FWD", false);
        break;
#endif
    case Page::controls:
        break;
    }
    display.number(126, 4, static_cast<std::int32_t>(index + 1), false);
    display.rectangle(0, detail::footer_y, 128, 1);
    display.text(4, 53, "BACK");
    display.text(dialog_ == Dialog::delete_line ? 36 : 45, 53,
                 dialog_ == Dialog::delete_line ? "NO" : "-");
    display.text(dialog_ == Dialog::delete_line ? 68 : 77, 53,
                 dialog_ == Dialog::delete_line ? "YES" : "+");
    display.text(100, 53,
                 editing_ || (dialog_ != Dialog::none) ? "OK"
                 : page_ == Page::controls             ? "RST"
                 : page_ == Page::monitor              ? "PAGE"
                 : line_page()                         ? "MENU"
                                                       : "EDIT");
    for (int x = 32; x < 128; x += 32) {
        display.rectangle(x, detail::footer_y, 1, 16);
    }
    if (dialog_ != Dialog::none) {
        display.rectangle(0, 0, 128, detail::header_height);
        display.text(1, 4, dialog_ == Dialog::actions ? "LINE ACTIONS" : "DELETE LINE?", false);
        if (dialog_ == Dialog::actions) {
            display.number(126, 4, static_cast<int>(action_) + 1, false);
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
        display.number(126, 28, static_cast<std::int32_t>(evaluation.status.index));
        display.text(1, 38, error_message(evaluation.status.code));
        return;
    }
    if (page_ == Page::curves) {
        render_curve(model, display);
        return;
    }
    const auto selected = row(model);
    const auto first = first_row(model);
    for (std::size_t line = first;
         (line < row_count(model)) && (line < (first + detail::visible_rows)); ++line) {
        const int y =
            detail::header_height + 1 + static_cast<int>(line - first) * detail::row_height;
        const bool ink = line != selected;
        if (!ink) {
            display.rectangle(0, y - 1, 128, detail::row_height);
        }
#if CORETX_MODUL_TANKMIX
        if (page_ == Page::tank) {
            const auto &tank = editing_ && (line == selected) ? tank_draft_ : model.tank;
            const int current = detail::tank_value(tank, line);
            display.text(1, y, detail::tank_fields[line], ink);
            if ((line == 0) || (line == 7) || (line == 8))
                display.text(104, y, current ? "ON" : "OFF", ink);
            else if ((line <= 4) || (line == 9))
                detail::indexed_label(display, 98, y, line <= 2 ? "I" : "CH",
                                      static_cast<std::size_t>(current), ink);
            else if (line == 10) {
                if (current != 0)
                    detail::indexed_label(display, 104, y, "C",
                                          static_cast<std::size_t>(current - 1), ink);
                else
                    display.text(104, y, "---", ink);
            } else
                display.number(126, y, current, ink);
        } else
#endif
            if (page_ == Page::controls) {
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
            display.number(126, y, line < analogs ? detail::to_percent(current) : current, ink);
        } else if (page_ == Page::monitor) {
            const auto &frame = evaluation.frame;
            const auto current = field == 0   ? frame.inputs[line]
                                 : field == 1 ? frame.mixes[line].raw() / MixValue::scale
                                              : frame.channels[line];
            detail::indexed_label(display, 1, y, field == 0 ? "I" : "CH", line, ink);
            detail::bar(display, y, current, 1536, ink);
            display.number(126, y, detail::to_percent(current), ink);
        } else if ((page_ == Page::inputs) || (page_ == Page::mixes)) {
            const bool input = page_ == Page::inputs;
            const bool active = input ? evaluation.frame.active_input_lines[line]
                                      : evaluation.frame.active_mix_lines[line];
            detail::activity_marker(display, y, active, ink);
#if CORETX_MODUL_TANKMIX
            if (!input && (model.mixes[line].role != MixRole::manual)) {
                const auto &mix = model.mixes[line];
                detail::indexed_label(display, 6, y, "CH", mix.destination, ink);
                display.small_text(31, y + 2, detail::tank_label(mix.role), ink);
                display.text(104, y, active ? "ON" : "OFF", ink);
                continue;
            }
#endif
            const auto destination =
                input ? model.inputs[line].destination : model.mixes[line].destination;
            const auto source = input ? model.inputs[line].source : model.mixes[line].source;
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
                    std::array<char, 6> buffer{};
                    display.text(98, y, detail::condition_label(condition, buffer, switch_names_),
                                 ink);
                } else {
                    display.text(104, y, "OFF", ink);
                }
            } else if (field == 0) {
                detail::draw_source(display, 98, y, source, ink, switch_names_);
            } else if (input) {
                const auto &item = model.inputs[line];
                switch (field) {
                case 1:
                    display.number(126, y, item.weight_percent.value(), ink);
                    break;
                case 2:
                    display.number(126, y, item.expo_percent.value(), ink);
                    break;
                case 3:
                    display.number(126, y, item.offset_percent.value(), ink);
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
                    if (item.curve == 0)
                        display.text(104, y, "OFF", ink);
                    else
                        detail::indexed_label(display, 110, y, "C", item.curve - 1U, ink);
                    break;
                }
            } else {
                const auto &item = model.mixes[line];
                switch (field) {
                case 1:
                    display.number(126, y, item.weight_percent.value(), ink);
                    break;
                case 2:
                    display.number(126, y, item.offset_percent.value(), ink);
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
                    if (item.curve == 0)
                        display.text(104, y, "OFF", ink);
                    else
                        detail::indexed_label(display, 110, y, "C", item.curve - 1U, ink);
                    break;
                }
            }
        } else {
            detail::indexed_label(display, 1, y, "CH", line, ink);
            const auto &output = model.outputs[line];
            if (field == 3) {
                display.text(104, y, output.reversed ? "YES" : "NO", ink);
            } else {
                display.number(126, y,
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
    if (notice_)
        display.small_text(1, 41, notice_);
}

constexpr Model simulator_model() noexcept {
    Model model{};
    model.inputs.resize<8>();
    model.mixes.resize<8>();
    for (std::uint8_t i = 0; i < 8; ++i) {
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
