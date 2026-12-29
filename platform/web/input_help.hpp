// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/application.hpp"
#include "boards/common/text_input.hpp"
#include "coretx/ui/detail/input_help_impl.hpp"
#include "platform/web/crsf_input_help.hpp"

namespace coretx::firmware {

[[nodiscard]] inline coretx::ui::ValueInput
InputMenu::value_input(const Diagnostics& diagnostics) const {
    namespace ui = coretx::ui;
    namespace tr = ui::tr;
    if (!visible_ || confirming_) {
        return {};
    }
    const auto item = entry(diagnostics, selected_);
    if (item.kind == Kind::calibration) {
        return {};
    }
    ui::ValueInput field{};
    field.id = 0x40000000U + (static_cast<std::uint32_t>(item.kind) << 12) +
               static_cast<std::uint32_t>(item.index) + (editing_ ? 0x10000U : 0U);
    field.value = editing_ ? draft_ : value(diagnostics);
    field.kind = ui::InputKind::choice;
    if (item.kind == Kind::analog_enable) {
        field.label = tr::menu_extra_analog;
        field.kind = ui::InputKind::toggle;
        field.maximum = 1;
    } else if (item.kind == Kind::virtual_analog) {
        field.label = virtual_analog_names[item.index];
        field.options = {{0, "Off"}, {1, "BT"}};
    } else if (item.kind == Kind::digital) {
        field.label = switch_names[auxiliary_count + item.index];
        const auto maximum = features::x9e ? 3 : digital_three_position(item.index) ? 2 : 1;
        for (int i{0}; i <= maximum; ++i) {
            if (i != static_cast<int>(DigitalInputMode::three_position) ||
                digital_three_position(item.index)) {
                field.options.push_back({i, std::string{digital_mode_name(i)}});
            }
        }
    } else {
        field.label = auxiliary_input_name(item.index);
        const auto maximum = features::x9e && item.index >= 10 ? 2
                            : features::bluetooth && item.index >= 6 ? 6 : 5;
        for (int i{0}; i <= maximum; ++i) {
            if constexpr (features::bluetooth && !features::extended_inputs) {
                if (item.index >= 6 && i != 0 && i != static_cast<int>(InputMode::bluetooth)) {
                    continue;
                }
            }
            field.options.push_back(
                {i, std::string{input_mode_names[static_cast<std::size_t>(i)]}});
        }
    }
    return field;
}

inline const char* InputMenu::prepare_value(const std::int64_t value, Diagnostics& diagnostics,
                                            const RadioOutput output, const bool writable,
                                            const bool busy, const char* storage_message) {
    if (!value_input(diagnostics).accepts(value)) {
        return coretx::ui::tr::bad_request;
    }
    if (!editing_) {
        (void)handle(Key::ok, diagnostics, output, writable, busy, storage_message);
    }
    if (!editing_) {
        return notice_ ? notice_ : coretx::ui::tr::bad_request;
    }
    draft_ = static_cast<int>(value);
    return nullptr;
}

[[nodiscard]] inline const char* InputMenu::value_notice() const noexcept { return notice_; }

template <typename CrsfModules>
template <typename Store>
[[nodiscard]] constexpr TextInput Menu<CrsfModules>::text_input(const Store& store) const noexcept {
    if (screen_ == MenuScreen::rename) {
        return {1U + static_cast<std::uint32_t>(model_slot_),
                coretx::ui::tr::menu_rename,
                {name_.data(), name_.size() - 1},
                menu_detail::name_characters,
                name_.size() - 1,
                true};
    }
    if ((screen_ == MenuScreen::multiswitch_button) && (selected_ == 0)) {
        const auto& label =
            editing_
                ? multiswitch_label_
                : store.data().model.multiswitch[multiswitch_slot_].labels[multiswitch_button_];
        return {0x100U +
                    static_cast<std::uint32_t>(multiswitch_slot_ * multiswitch_function_count +
                                               multiswitch_button_) +
                    (editing_ ? 0x10000U : 0U),
                coretx::ui::tr::multiswitch_text,
                {label.data(), label.size()},
                menu_detail::label_characters,
                label.size(),
                true};
    }
    return {};
}

template <typename CrsfModules>
template <typename Store>
constexpr const char* Menu<CrsfModules>::submit_text(const std::string_view text, Store& store,
                                                     Diagnostics& diagnostics,
                                                     const RadioOutput output) noexcept {
    const auto field = text_input(store);
    if (!field.accepts(text)) {
        return coretx::ui::tr::models_invalid_name;
    }
    if (store.busy() || !store.editable()) {
        return store.message() ? store.message() : coretx::ui::tr::bad_request;
    }
    if (screen_ == MenuScreen::rename) {
        name_.fill(' ');
        name_.back() = 0;
        std::copy(text.begin(), text.end(), name_.begin());
    } else {
        if (!editing_) {
            (void)handle(Key::ok, store, diagnostics, output);
        }
        multiswitch_label_.fill(0);
        std::copy(text.begin(), text.end(), multiswitch_label_.begin());
    }
    (void)handle(Key::ok_long, store, diagnostics, output);
    return notice_;
}

template <typename CrsfModules>
template <typename Store>
[[nodiscard]] inline coretx::ui::ValueInput Menu<CrsfModules>::value_input(
    const Store& store, const Diagnostics& diagnostics, const RadioOutput output) const {
    namespace ui = coretx::ui;
    namespace tr = ui::tr;
    const auto& model = store.data().model;
    if (screen_ == MenuScreen::editor) {
        if (!details_ && (!features::tankmix || editor_.page() != ui::Page::tank)) {
            return {};
        }
        auto field = editor_.value_input(model);
        if (field.id == 0) {
            return {};
        }
        const auto selected = editor_.selected_field();
        field.label = editor_.page() == ui::Page::inputs  ? menu_detail::input_fields[selected]
                      : editor_.page() == ui::Page::mixes ? menu_detail::mix_fields[selected]
                      : features::tankmix && editor_.page() == ui::Page::tank
                          ? menu_detail::tank_fields[editor_.selected_row(model)]
                          : menu_detail::output_fields[selected];
        return field;
    }
    ui::ValueInput field{};
    field.id = 0x300000U + (static_cast<std::uint32_t>(screen_) << 12) +
               static_cast<std::uint32_t>(selected_) + (editing_ ? 0x10000U : 0U);
    field.kind = ui::InputKind::number;
    const auto choices = [&field](const auto& labels) {
        field.kind = ui::InputKind::choice;
        for (std::size_t i{0}; i < labels.size(); ++i) {
            field.options.push_back({static_cast<std::int64_t>(i), std::string{labels[i]}});
        }
    };
    const auto toggle = [&field](const std::string_view label, const bool value) {
        field.label = label;
        field.kind = ui::InputKind::toggle;
        field.value = value;
        field.maximum = 1;
    };
    if (screen_ == MenuScreen::trims) {
        const auto physical = input_profile.trim_buttons ? selected_ / 2 : selected_;
        const bool mode = input_profile.trim_buttons && selected_ % 2 == 0;
        const auto axis = trim_axis(diagnostics.setup(), physical);
        if (axis == trim_count || (mode && features::secure_ui && output != RadioOutput::off)) {
            return {};
        }
        field.label =
            std::string{control_names[physical]} + " " + (mode ? tr::trim_mode : tr::trim_value);
        if (mode) {
            choices(std::array<std::string_view, 2>{tr::menu_trim, tr::trim_switch});
            field.value = (model.trim_switches >> physical) & 1U;
        } else {
            field.value = model.trims[axis].value();
            field.minimum = TrimSteps::minimum;
            field.maximum = TrimSteps::maximum;
        }
    } else if (screen_ == MenuScreen::dashboard_channels) {
        field.label = "BAR" + std::to_string(selected_ + 1);
        field.kind = ui::InputKind::choice;
        field.value = model.dashboard_channels[selected_];
        field.options.push_back({0, "--"});
        for (int i{1}; i <= static_cast<int>(channel_count); ++i) {
            field.options.push_back({i, "CH" + std::to_string(i)});
        }
    } else if (screen_ == MenuScreen::logical_editor) {
        field.id += static_cast<std::uint32_t>(logical_slot_) << 20;
        field.label = menu_detail::logical_fields[selected_];
        const auto& line = logical_draft_;
        if (selected_ == 0) {
            choices(menu_detail::logical_functions);
            field.value = static_cast<int>(line.function);
        } else if (selected_ == 1 || selected_ == 2) {
            const auto index = selected_ == 1 ? line.a : line.b;
            const auto inverted = selected_ == 1 ? line.inverted_a : line.inverted_b;
            field.kind = ui::InputKind::choice;
            if (coretx::detail::boolean_function(line.function)) {
                field.value = menu_detail::condition_choice(
                    {true, index, selected_ == 1 ? line.position_a : line.position_b, inverted});
                auto available = menu_detail::switch_choices(diagnostics);
                available.logical &= static_cast<std::uint8_t>(~(1U << logical_slot_));
                ui::detail::condition_options(field, available, condition_count + 1, &switch_names,
                                              false);
            } else if (selected_ == 1) {
                ui::detail::comparison_options(field, index, inverted, diagnostics.analog_mask(),
                                               diagnostics.switch_mask(), &switch_names);
            } else {
                return {};
            }
        } else if (selected_ == 3) {
            field.value = ui::detail::to_percent(line.threshold);
            field.minimum = -100;
            field.maximum = 100;
            field.unit = "%";
        } else {
            toggle(tr::menu_invert, line.inverted);
        }
    } else if (screen_ == MenuScreen::multiswitch && selected_ == multiswitch_page_count) {
        toggle(tr::menu_multiswitch, model.multiswitch_beep);
    } else if (screen_ == MenuScreen::multiswitch_page ||
               (screen_ == MenuScreen::multiswitch_button && selected_ != 0)) {
        field.id +=
            (std::uint32_t{multiswitch_slot_} << 20) + (std::uint32_t{multiswitch_button_} << 24);
        const auto& page = model.multiswitch[multiswitch_slot_];
        const auto& control = editing_ ? multiswitch_control_ : page.controls[multiswitch_button_];
        if (screen_ == MenuScreen::multiswitch_page) {
            if (selected_ == 0) {
                field.label = tr::multiswitch_address;
                field.value = page.address;
                field.minimum = -1;
                field.maximum = 255;
            } else if (selected_ == multiswitch_function_count + 1) {
                field.label = tr::multiswitch_layout;
                choices(std::array<std::string_view, 3>{"2 x 4", "2 x 2", "1 x 2"});
                field.value = static_cast<int>(page.layout);
            } else {
                return {};
            }
        } else if (selected_ == 1) {
            field.label = tr::multiswitch_type;
            choices(std::array<std::string_view, 2>{"S", "T"});
            field.value = (page.momentary >> multiswitch_button_) & 1U;
        } else if (selected_ == 2) {
            field.label = tr::multiswitch_output;
            field.kind = ui::InputKind::choice;
            field.value = control.output();
            for (int i{0}; i < 8; ++i) {
                field.options.push_back({i, std::to_string(i + 1)});
            }
        } else if (selected_ == 3) {
            field.label = tr::multiswitch_address;
            field.value = control.address();
            field.minimum = -1;
            field.maximum = 255;
        } else {
            field.label = tr::menu_switch;
            field.kind = ui::InputKind::choice;
            field.value = menu_detail::condition_choice(control.condition());
            ui::detail::condition_options(field, menu_detail::switch_choices(diagnostics),
                                          switch_count + logical_switch_count, &switch_names);
        }
    } else if (screen_ == MenuScreen::setup && features::crsf &&
               selected_ == crsf_dashboard_row) {
        toggle(tr::menu_crsf_dashboard, model.crsf_dashboard);
    } else if (screen_ == MenuScreen::setup && features::telemetry_dashboard &&
               selected_ == telemetry_row) {
        toggle(tr::menu_telemetry_dashboard, model.telemetry_dashboard.enabled);
    } else if (screen_ == MenuScreen::radio) {
        if (features::secure_ui && output != RadioOutput::off) {
            return {};
        }
        if (selected_ == trim_beep_row) {
            toggle(tr::menu_trim_beep, diagnostics.input_setup().trim_beep);
        } else if (features::crsf && selected_ == menu_detail::external_module_row) {
            if (output == RadioOutput::external) {
                return {};
            }
            toggle(tr::menu_external_module, diagnostics.input_setup().external_module);
        } else if (features::crsf && selected_ == menu_detail::external_module_polarity_row) {
            if (output != RadioOutput::off) {
                return {};
            }
            field.label = tr::menu_external_module_polarity;
            choices(std::array<std::string_view, 2>{"NEG", "POS"});
            field.value = input_profile.external_module_active_high !=
                          diagnostics.input_setup().external_module_inverted;
        } else if (features::crsf && selected_ == menu_detail::crsf_baud_row) {
            if (output != RadioOutput::off) {
                return {};
            }
            field.label = tr::menu_baud;
            field.kind = ui::InputKind::choice;
            field.value = supported_crsf_baud(diagnostics.input_setup().crsf_baud);
            for (std::size_t i{0}; i < crsf_selectable_baudrates; ++i) {
                field.options.push_back(
                    {static_cast<std::int64_t>(i), std::to_string(crsf_baudrates[i].rate)});
            }
        } else if (features::bluetooth && selected_ == bluetooth_row) {
            toggle(tr::menu_bluetooth, diagnostics.input_setup().bluetooth);
        } else if (features::bluetooth && selected_ == bluetooth_baud_row) {
            field.label = tr::menu_bluetooth_baud;
            field.kind = ui::InputKind::choice;
            field.value = diagnostics.input_setup().bluetooth_baud;
            for (std::size_t i{0}; i < bluetooth_baudrates.size(); ++i) {
                field.options.push_back(
                    {static_cast<std::int64_t>(i), std::to_string(bluetooth_baudrates[i])});
            }
        } else {
            return {};
        }
    } else if (screen_ == MenuScreen::rf) {
        const auto index = selected_;
        const auto arming_row = menu_detail::arming_mode_row(
            menu_detail::bind_available(store.data().radio.output));
        if ((features::crsf && index >= arming_row && output != RadioOutput::off) ||
            (index == 2 && menu_detail::bind_available(store.data().radio.output)) ||
            (output != RadioOutput::off && index != 0 && (features::secure_ui || index >= 2))) {
            return {};
        }
        field.kind = ui::InputKind::choice;
        if (features::crsf && index == arming_row) {
            field.label = tr::menu_elrs_arm_mode;
            choices(std::array<std::string_view, 2>{"CH5", tr::elrs_arm_switch});
            field.value = model.elrs_arming.switch_mode;
        } else if (features::crsf && index == arming_row + 1) {
            field.label = tr::menu_elrs_arm_switch;
            field.value = menu_detail::condition_choice(model.elrs_arming.condition);
            ui::detail::condition_options(field, menu_detail::switch_choices(diagnostics),
                                          condition_count + 1, &switch_names, true);
        } else if (index == 0) {
            field.label = tr::radio_output;
            field.value = static_cast<int>(store.data().radio.output);
            field.options.push_back({0, std::string{tr::radio_off}});
            if (features::a7105) {
                field.options.push_back({1, "AFHDS2A"});
            }
            if (features::crsf && diagnostics.input_setup().external_module) {
                field.options.push_back({2, "CRSF"});
            }
        } else if (index == 1) {
            field.label = tr::menu_format;
            choices(std::array<std::string_view, 2>{"14 RC", "16 RC"});
            field.value = static_cast<int>(store.data().radio.channel_mode);
        } else {
            field.label = tr::menu_receiver_output;
            choices(std::array<std::string_view, 2>{"i-BUS", "S.BUS"});
            field.value = static_cast<int>(store.data().radio.receiver_output);
        }
    } else {
        return {};
    }
    if (editing_ && screen_ != MenuScreen::logical_editor) {
        field.value = draft_value_;
    }
    return field;
}

template <typename CrsfModules>
template <typename Store>
inline const char* Menu<CrsfModules>::prepare_value(const std::int64_t value, Store& store,
                                                    Diagnostics& diagnostics,
                                                    const RadioOutput output) {
    const auto field = value_input(store, diagnostics, output);
    if (!field.accepts(value)) {
        return coretx::ui::tr::bad_request;
    }
    if (screen_ == MenuScreen::editor) {
        const auto error = editor_.submit_value(store.data().model, value);
        diagnostics.refresh_model();
        if (error) {
            return error;
        }
        if (editor_.take_changed() && !store.save()) {
            return store.message() ? store.message() : coretx::ui::tr::bad_request;
        }
        return nullptr;
    }
    if (field.kind == coretx::ui::InputKind::toggle &&
        (screen_ == MenuScreen::radio || screen_ == MenuScreen::setup ||
         screen_ == MenuScreen::multiswitch)) {
        return nullptr;
    }
    if (!editing_) {
        (void)handle(Key::ok, store, diagnostics, output);
    }
    if (!editing_) {
        return notice_ ? notice_ : coretx::ui::tr::bad_request;
    }
    if (screen_ == MenuScreen::logical_editor) {
        if (selected_ == 1 || selected_ == 2) {
            if (coretx::detail::boolean_function(logical_draft_.function)) {
                const auto condition = menu_detail::select_condition(static_cast<int>(value));
                auto& line = logical_draft_;
                if (selected_ == 1) {
                    line.a = condition.index();
                    line.position_a = condition.position();
                    line.inverted_a = condition.inverted();
                } else {
                    line.b = condition.index();
                    line.position_b = condition.position();
                    line.inverted_b = condition.inverted();
                }
            } else if (selected_ == 1) {
                logical_draft_.inverted_a = value < 0;
                logical_draft_.a = static_cast<std::uint8_t>((value < 0 ? -value : value) - 1);
            }
        } else if (selected_ == 4) {
            logical_draft_.inverted = value != 0;
        } else {
            change_logical(static_cast<int>(value - field.value),
                           menu_detail::switch_choices(diagnostics), diagnostics);
        }
    } else {
        draft_value_ = static_cast<int>(value);
    }
    return nullptr;
}

template <typename CrsfModules>
[[nodiscard]] inline bool Menu<CrsfModules>::value_needs_confirmation() const noexcept {
    return screen_ != MenuScreen::editor;
}

template <typename CrsfModules>
[[nodiscard]] inline const char* Menu<CrsfModules>::value_notice() const noexcept {
    return notice_;
}

template <typename Board, typename Input>
[[nodiscard]] inline bool Application<Board, Input>::editor_storage_ready() const noexcept
    requires(features::web_input_help)
{
    return state_ == ApplicationState::running &&
           recovery_ == Recovery::none && !shutting_down() && !storage_pending() &&
           storage_.models.editable() && !input_menu_.visible() &&
           (!has_crsf_ui || !crsf_menu_visible()) && menu_.screen() != MenuScreen::logical_editor &&
           menu_.screen() != MenuScreen::rename;
}

template <typename Board, typename Input>
[[nodiscard]] inline bool Application<Board, Input>::model_editor_ready() const noexcept
    requires(features::web_input_help)
{
    return output_ == RadioOutput::off && editor_storage_ready();
}

template <typename Board, typename Input>
[[nodiscard]] inline bool Application<Board, Input>::live_switch_label_ready() const noexcept
    requires(features::web_input_help)
{
    return features::switch_labels && output_ != RadioOutput::off && editor_storage_ready() &&
           !menu_.editing() && !model_transfer_active();
}

template <typename Board, typename Input>
inline const char* Application<Board, Input>::save_live_switch_label(
    const std::size_t index, const MultiSwitchLabel& label) noexcept
    requires(features::web_input_help && features::switch_labels)
{
    auto& store = storage_.models;
    auto& model = store.data().model;
    if (!live_switch_label_ready() || !SwitchLabelUsage{model, diagnostics_}.editable(index)) {
        return coretx::ui::tr::bad_request;
    }
    auto& stored = model.switch_label_settings().position_text[index];
    if (stored == label) return nullptr;
    const auto previous = stored;
    stored = label;
    if (!store.save()) {
        stored = previous;
        return store.message() ? store.message() : coretx::ui::tr::bad_request;
    }
    request_redraw(Board::now_us());
    return nullptr;
}

template <typename Board, typename Input>
[[nodiscard]] inline bool Application<Board, Input>::input_setup_ready() const noexcept
    requires(features::web_input_help)
{
    return transfer_ready(storage_.models.active()) && storage_.input.writable() &&
           !model_transfer_active();
}

template <typename Board, typename Input>
inline const char* Application<Board, Input>::apply_input_setup(const InputSetup& setup) noexcept
    requires(features::web_input_help)
{
    if (output_ != RadioOutput::off) {
        return coretx::ui::tr::menu_rf_off;
    }
    if (!input_setup_ready() || !valid_input_setup(setup)) {
        return coretx::ui::tr::bad_request;
    }
    if (!storage_.input.save(setup)) {
        return storage_.input.message() ? storage_.input.message() : coretx::ui::tr::bad_request;
    }
    if (!diagnostics_.set_input_setup(storage_.input.setup())) {
        return coretx::ui::tr::bad_request;
    }
    apply_inputs();
    drawn_at_ = Board::now_us() - redraw_interval;
    return state_ == ApplicationState::running ? nullptr
           : radio_message_                   ? radio_message_
                                               : coretx::ui::tr::bad_request;
}

template <typename Board, typename Input>
inline bool Application<Board, Input>::import_editor_model(const models::Record& record) noexcept
    requires(features::web_input_help)
{
    if (!model_editor_ready() || !storage_.models.import_active(record, true)) {
        return false;
    }
    menu_ = {};
    drawn_at_ = Board::now_us() - redraw_interval;
    return true;
}

template <typename Board, typename Input>
[[nodiscard]] inline std::uint32_t Application<Board, Input>::input_revision() const noexcept
    requires(features::web_input_help)
{
    return web_input_.revision;
}

template <typename Board, typename Input>
[[nodiscard]] inline coretx::ui::ValueInput Application<Board, Input>::value_input() const
    requires(features::web_input_help)
{
    if (state_ != ApplicationState::running || recovery_ != Recovery::none || shutting_down()) {
        return {};
    }
    if constexpr (has_crsf_ui) {
        if (crsf_menu_visible()) {
            return crsf_.menu.value_input(ExternalRFModule::config());
        }
    }
    if (input_menu_.visible()) {
        if (!storage_.input.writable() || storage_.memory_busy() || storage_.input.can_recover() ||
            (features::secure_ui && output_ != RadioOutput::off)) {
            return {};
        }
        return input_menu_.value_input(diagnostics_);
    }
    if (storage_.models.busy() || !storage_.models.editable() || storage_.settings_busy()) {
        return {};
    }
    if constexpr (!minimal_ui) {
        return menu_.value_input(storage_.models, diagnostics_, output_);
    }
    return {};
}

template <typename Board, typename Input>
inline const char* Application<Board, Input>::submit_value(const std::int64_t value)
    requires(features::web_input_help)
{
    const auto field = value_input();
    if (!field.accepts(value)) {
        return coretx::ui::tr::bad_request;
    }
    const char* error{};
    radio_message_ = nullptr;
    if constexpr (has_crsf_ui) {
        if (crsf_menu_visible()) {
            error = crsf_.menu.submit_value(value, ExternalRFModule::config(), Board::now_us());
            drawn_at_ = Board::now_us() - redraw_interval;
            return error;
        }
    }
    if (input_menu_.visible()) {
        error = input_menu_.prepare_value(value, diagnostics_, output_, storage_.input.writable(),
                                          storage_.memory_busy(), storage_.input.message());
        if (!error) {
            handle_input_menu(Key::ok);
            error = input_menu_.value_notice();
        }
    } else if constexpr (!minimal_ui) {
        error = menu_.prepare_value(value, storage_.models, diagnostics_, output_);
        if (!error && menu_.value_needs_confirmation()) {
            if (field.kind != coretx::ui::InputKind::toggle || value != field.value ||
                (menu_.screen() != MenuScreen::radio && menu_.screen() != MenuScreen::setup &&
                 menu_.screen() != MenuScreen::multiswitch)) {
                handle_menu(Key::ok, Board::now_us());
            }
            if (menu_.screen() == MenuScreen::logical_editor) {
                handle_menu(Key::ok_long, Board::now_us());
            }
            error = menu_.value_notice();
        }
    } else {
        return coretx::ui::tr::bad_request;
    }
    drawn_at_ = Board::now_us() - redraw_interval;
    return error ? error : radio_message_;
}

template <typename Board, typename Input>
[[nodiscard]] inline TextInput Application<Board, Input>::text_input() const noexcept
    requires(features::web_input_help)
{
    if ((state_ != ApplicationState::running) || (recovery_ != Recovery::none) || shutting_down() ||
        input_menu_.visible()) {
        return {};
    }
    if constexpr (has_crsf_ui) {
        if (crsf_menu_visible()) {
            return crsf_.menu.text_input(ExternalRFModule::config());
        }
    }
    if (storage_.models.busy() || !storage_.models.editable()) {
        return {};
    }
    if constexpr (!minimal_ui) {
        return menu_.text_input(storage_.models);
    }
    return {};
}

template <typename Board, typename Input>
inline const char* Application<Board, Input>::submit_text(const std::string_view text) noexcept
    requires(features::web_input_help)
{
    if (!text_input().accepts(text)) {
        return coretx::ui::tr::bad_request;
    }
    const char* error{};
    if constexpr (has_crsf_ui) {
        if (crsf_menu_visible()) {
            error = crsf_.menu.submit_text(text, ExternalRFModule::config(), Board::now_us());
            drawn_at_ = Board::now_us() - redraw_interval;
            return error;
        }
    }
    if constexpr (!minimal_ui) {
        error = menu_.submit_text(text, storage_.models, diagnostics_, output_);
    } else {
        return coretx::ui::tr::bad_request;
    }
    drawn_at_ = Board::now_us() - redraw_interval;
    return error;
}

} // namespace coretx::firmware
