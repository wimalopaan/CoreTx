// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/ui/input_help.hpp"
#include "coretx/ui/ui.hpp"

namespace coretx::ui {

namespace detail {

inline std::string source_name(const Source& source, const SwitchNames* names) {
    switch (source.kind) {
    case SourceKind::analog:
        return std::string{analog_names[source.index]};
    case SourceKind::input:
        return "I" + std::to_string(source.index + 1);
    case SourceKind::maximum:
        return "MAX";
    case SourceKind::switch_position:
        if (source.index == dashboard_switch_index) {
            return "Dashboard";
        }
        if (logical_index(source.index)) {
            return "L" + std::to_string(source.index - switch_count + 1);
        }
        if (multiswitch_index(source.index)) {
            const auto index = source.index - multiswitch_switch_base;
            return "M" + std::to_string(index / multiswitch_function_count + 1) +
                   std::to_string(index % multiswitch_function_count + 1);
        }
        return names ? std::string{(*names)[source.index]} : "?";
    }
    return "?";
}

inline void comparison_options(ValueInput& field, const std::uint8_t index, const bool inverted,
                               const std::uint32_t analogs, const std::uint32_t switches,
                               const SwitchNames* names) {
    field.value = (inverted ? -1 : 1) * (index + 1);
    const auto resolved = resolve_source(comparison_source(index), analogs, switches);
    for (std::size_t i{0}; i < analog_count + switch_count; ++i) {
        const auto source = comparison_source(i);
        if (source.kind == SourceKind::analog ? (analogs & (1U << source.index)) == 0
                                              : (switches & (1U << source.index)) == 0) {
            continue;
        }
        const auto label = source_name(source, names);
        const auto value = static_cast<std::int64_t>(
            source.kind == resolved.kind && source.index == resolved.index ? index + 1 : i + 1);
        field.options.push_back({value, label});
        field.options.push_back({-value, "-" + label});
    }
}

inline void condition_options(ValueInput& field, const SwitchChoices& choices,
                              const std::size_t count, const SwitchNames* names,
                              const bool allow_off = true) {
    const int limit = static_cast<int>(count) * condition_positions;
    for (int value{-limit}; value <= limit; ++value) {
        if (value == 0) {
            if (allow_off) {
                field.options.push_back({0, "--"});
            }
        } else {
            const auto condition = select_condition(value);
            if (condition_available(condition, choices)) {
                ConditionLabelBuffer label{};
                field.options.push_back(
                    {value, std::string{condition_label(condition, label, names)}});
            }
        }
    }
}

} // namespace detail

inline bool ModelEditor::select_field(const Model& model, const std::size_t selected,
                                      const std::uint8_t field) {
    if (editing_ || selected >= row_count(model) || field >= detail::field_count(page_)) {
        return false;
    }
    rows_[detail::page_index(page_)] = static_cast<std::uint8_t>(selected);
    fields_[detail::page_index(page_)] = field;
    return true;
}

inline ValueInput ModelEditor::value_input(const Model& model, const bool include_readonly) const {
    if (dialog_ != Dialog::none || (managed_mix(model) && !include_readonly) ||
        (page_ != Page::inputs && page_ != Page::mixes && page_ != Page::outputs &&
         (!firmware::features::tankmix || page_ != Page::tank)) ||
        row_count(model) == 0) {
        return {};
    }
    const auto selected = row(model);
    const auto field = selected_field();
    if (firmware::features::tankmix && page_ == Page::tank && selected == 10) {
        return {};
    }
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
        detail::condition_options(result, switch_choices(model), condition_count + 1, switch_names_);
    } else if (line_page() && field == 0) {
        const auto stored =
            resolve_source(detail::select_source(static_cast<int>(result.value), false),
                           analog_sources_, switch_sources_);
        for (int i{range.minimum}; i <= range.maximum; ++i) {
            const auto source = detail::select_source(i, false);
            if (source_available(source, model)) {
                result.options.push_back(
                    {source.kind == stored.kind && source.index == stored.index ? result.value : i,
                     detail::source_name(source, switch_names_)});
            }
        }
    } else if (extra == 0) {
        for (int i{range.minimum}; i <= range.maximum; ++i) {
            result.options.push_back(
                {i, (page_ == Page::inputs ? "I" : "CH") + std::to_string(i + 1)});
        }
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
        for (int i{2}; i <= range.maximum; ++i) {
            result.options.push_back(
                {i, std::string{detail::analog_names[static_cast<std::size_t>(i - 2)]}});
        }
    } else if (page_ == Page::inputs && field == 5) {
        result.options = {{0, "+/-"}, {1, "-"}, {2, "+"}};
    } else if (page_ == Page::mixes && field == 3) {
        result.options = {{0, "+="}, {1, "*="}, {2, ":="}};
    } else if ((page_ == Page::inputs && field == detail::input_curve_field) ||
               (page_ == Page::mixes && field == detail::mix_curve_field)) {
        result.options.push_back({0, "--"});
        for (int i{1}; i <= range.maximum; ++i) {
            result.options.push_back({i, "C" + std::to_string(i)});
        }
    } else if (firmware::features::tankmix && page_ == Page::tank) {
        if (selected == 0 || selected == 7 || selected == 8) {
            result.kind = InputKind::toggle;
        } else if (selected == 5 || selected == 6) {
            result.kind = InputKind::number;
            result.unit = "%";
        } else {
            for (int i{range.minimum}; i <= range.maximum; ++i) {
                result.options.push_back({i, (selected <= 2 ? "I" : "CH") + std::to_string(i + 1)});
            }
        }
    }
    return result;
}

inline const char* ModelEditor::submit_value(Model& model, const std::int64_t candidate) {
    if (!value_input(model).accepts(candidate)) {
        return "VALUE OUT OF RANGE";
    }
    notice_ = nullptr;
    if (!editing_) {
        begin_edit(model);
    }
    if (!editing_) {
        return notice_ ? notice_ : "READ ONLY";
    }
    if ((page_ == Page::outputs) && (selected_field() < 3)) {
        if (candidate != detail::to_percent(value(model), 1000)) {
            set_value(model, detail::from_percent(static_cast<int>(candidate), 1000));
        }
    } else {
        set_value(model, static_cast<int>(candidate));
    }
    if (notice_) {
        return notice_;
    }
    commit_edit(model);
    return notice_;
}

} // namespace coretx::ui
