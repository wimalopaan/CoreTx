// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/controls.hpp"
#include "coretx/ui/ui.hpp"

namespace coretx::firmware {
namespace output_dashboard_detail {

template <std::size_t Capacity> struct Text {
    std::array<char, Capacity> bytes{};
    std::size_t size{};

    constexpr void append(const std::string_view text) noexcept {
        for (const auto ch : text) {
            if (size < Capacity) bytes[size++] = ch;
        }
    }
    constexpr void number(const std::size_t value) noexcept {
        if (value >= 10) number(value / 10);
        if (size < Capacity) bytes[size++] = static_cast<char>('0' + value % 10);
    }
    [[nodiscard]] constexpr std::string_view view() const noexcept {
        return {bytes.data(), size};
    }
};

constexpr void condition(auto& text, const Condition& condition) noexcept {
    if (!condition.enabled()) return;
    ui::detail::ConditionLabelBuffer buffer{};
    text.append("[");
    text.append(ui::detail::condition_label(condition, buffer, switch_names));
    text.append("]");
}

constexpr void source(auto& text, const Source& source) noexcept {
    if (source.inverted) text.append("-");
    switch (source.kind) {
    case SourceKind::maximum:
        text.append("MAX");
        break;
    case SourceKind::input:
        text.append("I");
        text.number(source.index + 1U);
        break;
    case SourceKind::analog:
        text.append(source.index >= analog_count ? "?"
                    : features::t12 && (source.index == 4 || source.index == 5)
                        ? switch_names[source.index]
                        : ui::detail::analog_names[source.index]);
        break;
    case SourceKind::switch_position:
        if (logical_index(source.index)) {
            text.append("V");
            text.number(source.index - switch_count + 1U);
        } else if (multiswitch_index(source.index)) {
            const auto index = source.index - multiswitch_switch_base;
            text.append("M");
            text.number(index / multiswitch_function_count + 1);
            text.number(index % multiswitch_function_count + 1);
        } else {
            text.append(source.index < switch_names.size() ? switch_names[source.index] : "?");
        }
        break;
    }
}

template <typename Visit>
constexpr void visit(const Model& model, const std::size_t channel, Visit&& path) noexcept {
    for (std::size_t i{}; i < model.mixes.size(); ++i) {
        const auto& mix = model.mixes[i];
        if (mix.destination != channel) continue;
        bool mapped{};
        if (mix.source.kind == SourceKind::input) {
            for (const auto& input : model.inputs) {
                if (input.destination != mix.source.index) continue;
                mapped = true;
                path(i, mix, &input);
            }
        }
        if (!mapped) path(i, mix, static_cast<const InputLine*>(nullptr));
    }
}

inline constexpr int path_x = features::x9e ? 72 : 56;
inline constexpr std::size_t path_width = (ui::Framebuffer::width - path_x) / 4;
struct Paths {
    Text<path_width> text{};
    std::size_t remaining{};
    std::size_t next_column{}, previous_column{};
};

[[nodiscard]] constexpr Paths paths(const Model& model, const std::size_t channel,
                                    std::size_t offset, const std::uint32_t analogs,
                                    const std::uint32_t switches,
                                    std::size_t column = 0) noexcept {
    Paths result{};
    std::size_t count{};
    visit(model, channel, [&](auto, const auto&, const auto*) { ++count; });
    if (!count) return result;
    offset = std::min(offset, count - 1);
    result.remaining = count - offset;
    if (offset || column) result.text.append("<");
    std::size_t index{}, shown{};
    bool full{};
    visit(model, channel, [&](const auto i, const auto& mix, const auto* input) {
        if (index++ < offset || full) return;
        Text<32> path{};
        condition(path, mix.condition);
        if (input) {
            source(path, resolve_source(input->source, analogs, switches));
            path.append(">");
            condition(path, input->condition);
        }
        source(path, resolve_source(mix.source, analogs, switches));
        path.append(">M");
        path.number(i + 1);
        Text<6> suffix{};
        if (result.remaining > 1) {
            suffix.append(";+");
            suffix.number(result.remaining - 1);
        }
        if (result.text.size + (shown != 0) + path.size + suffix.size > path_width) {
            full = true;
            if (!shown) {
                const auto width = path_width - 2 - suffix.size;
                column = std::min(column, ((path.size - 1) / width) * width);
                result.text.append({path.bytes.data() + column, std::min(width, path.size - column)});
                if (column + width < path.size) {
                    result.text.append(">");
                    result.next_column = column + width;
                }
                result.previous_column = column >= width ? column - width : 0;
                --result.remaining;
            }
            return;
        }
        if (shown++) result.text.append(";");
        result.text.append(path.view());
        --result.remaining;
    });
    if (result.remaining) {
        result.text.append(";+");
        result.text.number(result.remaining);
    }
    return result;
}

} // namespace output_dashboard_detail

class OutputDashboard {
  public:
    constexpr bool handle(const Key key, const Diagnostics& state) noexcept {
        const auto& model = state.model();
        if constexpr (!features::x9e) {
            if (!selecting_) {
                if (key != Key::ok) return false;
                selecting_ = true;
                return true;
            }
        }
        if (key == Key::up || key == Key::down) {
            channel_ = (channel_ + (key == Key::down ? 1 : channel_count - 1)) % channel_count;
            offset_ = column_ = 0;
        } else if (key == Key::ok || key == Key::cancel) {
            const auto path = output_dashboard_detail::paths(model, channel_, offset_,
                state.analog_mask(), state.switch_mask(), column_);
            if (key == Key::ok) {
                if (path.next_column) {
                    column_ = path.next_column;
                } else if (path.remaining) {
                    ++offset_;
                    column_ = 0;
                }
            } else if (column_) {
                column_ = path.previous_column;
            } else if (offset_) {
                --offset_;
            } else if constexpr (!features::x9e) {
                selecting_ = false;
            }
        } else {
            return false;
        }
        return true;
    }

    constexpr void render(const Diagnostics& state, ui::Framebuffer& display) const noexcept {
        namespace detail = output_dashboard_detail;
        display.clear();
        display.small_text(0, 0, ui::tr::outputs_dashboard);
        constexpr std::size_t rows = 6;
        const auto first = (channel_ / rows) * rows;
        for (auto ch = first; ch < std::min(first + rows, channel_count); ++ch) {
            const auto y = 10 + static_cast<int>(ch - first) * 8;
            const bool selected = ch == channel_ && (features::x9e || selecting_);
            if (selected) display.rectangle(0, y - 1, ui::Framebuffer::width, 7);
            detail::Text<2> channel{};
            if (ch < 9) channel.append("0");
            channel.number(ch + 1);
            display.small_text(0, y, channel.view(), !selected);
            display.small_text(features::x9e ? 12 : 8, y,
                               output_name_text(state.model().output_names[ch]), !selected);
            detail::Text<6> value{};
            if (state.calibrated() && state.output_valid()) {
                const auto percent = coretx::detail::round_divide(
                    state.evaluation().frame.channels[ch] * 100, resolution);
                value.append(percent < 0 ? "-" : percent > 0 ? "+" : "");
                value.number(static_cast<std::size_t>(percent < 0 ? -percent : percent));
                value.append("%");
            } else {
                value.append("--");
            }
            display.small_text(detail::path_x - 4 - static_cast<int>(value.size) * 4,
                               y, value.view(), !selected);
            const auto path = detail::paths(state.model(), ch, selected ? offset_ : 0,
                                            state.analog_mask(), state.switch_mask(),
                                            selected ? column_ : 0);
            display.small_text(detail::path_x, y, path.text.view(), !selected);
        }
        display.small_text(0, 58, features::x9e ? ui::tr::outputs_dashboard_help
            : selecting_ ? ui::tr::outputs_dashboard_paths : ui::tr::outputs_dashboard_select);
    }

    constexpr void reset_paths() noexcept {
        offset_ = column_ = 0;
        selecting_ = false;
    }

  private:
    std::size_t channel_{}, offset_{}, column_{};
    bool selecting_{};
};

struct DisabledOutputDashboard {
    constexpr void reset_paths() noexcept {}
    constexpr bool handle(Key, const Diagnostics&) noexcept { return false; }
    constexpr void render(const Diagnostics&, ui::Framebuffer&) const noexcept {}
};
} // namespace coretx::firmware
