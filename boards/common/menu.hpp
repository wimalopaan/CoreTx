// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/x9e/top_status.hpp"

#include "boards/common/crsf_modules.hpp"
#include "boards/common/model_storage.hpp"
#include "boards/common/multiswitch_ui.hpp"
#include "boards/common/switch_names.hpp"
#include "coretx/ui/translation.hpp"
#include "coretx/ui/ui.hpp"

#include <algorithm>
#include <utility>

namespace coretx::firmware {

struct TextInput;

enum class MenuCommand : std::uint8_t {
    none,
    output,
    format,
    receiver_output,
    bind,
    baud,
    calibrate,
    crsf_config,
    input_setup,
    trim_beep,
    backlight_timeout,
    external_module,
    external_module_polarity,
    auxiliary_crsf_setting,
    bluetooth,
    bluetooth_baud,
    initialize_models,
    model_review,
    serial_model_transfer,
    rx_voltage_changed,
    reset_top_hf,
    reset_top_operation,
    top_battery,
    clear_top_hf_slot
};
enum class MenuScreen : std::uint8_t {
    dashboard,
    root,
    models,
    model_actions,
    rename,
    delete_model,
    initialize_models,
    setup,
    radio,
    rf,
    editor,
    dashboard_channels,
    logical_switches,
    logical_editor,
    multiswitch,
    multiswitch_page,
    multiswitch_button,
    trims,
    curves,
    model_review,
    rx_voltage,
    crsf_channel_blocks,
    switch_labels,
    rename_output,
    reset_top_hf,
    reset_top_operation
};

namespace menu_detail {
inline constexpr std::size_t input_setup_row = 0;
inline constexpr std::size_t calibration_row = 1;
inline constexpr std::size_t external_module_row = 2;
inline constexpr std::size_t external_module_polarity_row =
    external_module_row + (features::crsf ? 1U : 0U);
inline constexpr bool adjustable_module_polarity =
    features::crsf && !features::t12 && !features::x9e;
inline constexpr std::size_t crsf_baud_row =
    external_module_polarity_row + (adjustable_module_polarity ? 1U : 0U);
inline constexpr std::size_t first_auxiliary_crsf_row =
    crsf_baud_row + (features::crsf ? 1U : 0U);

struct AuxiliaryCrsfSetting {
    bool InputSetup::*enabled;
    std::uint8_t InputSetup::*baud;
    std::string_view label;

    [[nodiscard]] constexpr int value(const InputSetup& setup, const bool baud_row) const noexcept {
        return baud_row ? supported_crsf_baud(setup.*baud) : setup.*enabled;
    }
};

template <typename Modules>
inline constexpr auto auxiliary_crsf_settings = []<std::size_t... I>(std::index_sequence<I...>) {
    return std::array<AuxiliaryCrsfSetting, sizeof...(I)>{AuxiliaryCrsfSetting{
        std::tuple_element_t<I + 1, Modules>::enabled, std::tuple_element_t<I + 1, Modules>::baud,
        std::tuple_element_t<I + 1, Modules>::label}...};
}(std::make_index_sequence<(std::tuple_size_v<Modules> > 0 ? std::tuple_size_v<Modules> - 1 : 0)>{});
inline constexpr bool rf_settings = features::a7105 || features::crsf;
[[nodiscard]] constexpr bool bind_available(const RadioOutput configured_output) noexcept {
    return features::a7105 && configured_output == RadioOutput::internal;
}
[[nodiscard]] constexpr std::size_t arming_mode_row(const bool show_bind) noexcept {
    return 1U + 2U * features::a7105 + show_bind;
}
inline constexpr std::size_t inputs_row = 0;
inline constexpr std::size_t trim_row = inputs_row + 1;
inline constexpr std::size_t curves_row = trim_row + 1;
inline constexpr std::size_t logical_row = curves_row + 1;
inline constexpr std::size_t mixes_row = logical_row + 1;
inline constexpr std::size_t tank_row = mixes_row + 1;
inline constexpr std::size_t outputs_row = tank_row + features::tankmix;
inline constexpr std::size_t rf_row = outputs_row + 1;
inline constexpr std::size_t channel_block_row = rf_row + rf_settings;
namespace tr = coretx::ui::tr;
inline constexpr auto name_characters = output_name_characters;
inline constexpr std::string_view label_characters =
    " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.";
constexpr void change_label_character(char& character, const bool increase) noexcept {
    const auto found = label_characters.find(character);
    const auto size = label_characters.size();
    character = label_characters[((found == std::string_view::npos ? 0 : found) +
                                  (increase ? 1 : size - 1)) % size];
}
inline constexpr std::size_t visible_rows = 4;
inline constexpr int list_y = 12;
inline constexpr int row_height = 10;
inline constexpr int footer_split = 64;
inline constexpr std::array input_fields{
    tr::menu_source, tr::menu_weight, tr::menu_expo,   tr::menu_offset, tr::menu_trim,
    tr::menu_side,   tr::menu_invert, tr::menu_target, tr::menu_switch, tr::menu_curve};
inline constexpr std::array mix_fields{tr::menu_source,    tr::menu_weight, tr::menu_offset,
                                       tr::menu_multiplex, tr::menu_trim,   tr::menu_invert,
                                       tr::menu_target,    tr::menu_switch, tr::menu_curve};
static_assert(input_fields.size() == coretx::ui::detail::input_fields.size());
static_assert(mix_fields.size() == coretx::ui::detail::mix_fields.size());
inline constexpr std::array output_fields{tr::menu_minimum, tr::menu_maximum, tr::menu_subtrim,
                                          tr::menu_reverse};
inline constexpr std::array actions{tr::menu_new, tr::menu_copy, tr::menu_delete, tr::menu_move_up,
                                    tr::menu_move_down};
inline constexpr std::array tank_fields{
    tr::tank_enabled,     tr::tank_drive,         tr::tank_steering,   tr::tank_left,
    tr::tank_right,       tr::tank_gain,          tr::tank_hysteresis, tr::tank_reversal,
    tr::tank_third_motor, tr::tank_third_channel, tr::tank_third_curve};

constexpr const char* tank_label(const MixRole role) noexcept {
    return role == MixRole::tank_drive     ? tr::tank_drive_line
           : role == MixRole::tank_forward ? tr::tank_forward
           : role == MixRole::tank_third   ? tr::tank_third_line
                                           : tr::tank_reverse;
}
inline constexpr std::array<std::string_view, 11> logical_functions{
    "--", "A > X", "A < X", "A = X", "A != X", "A >= X", "A <= X", "AND", "OR", "XOR", "SRFF"};
inline constexpr std::array logical_fields{tr::menu_function, tr::menu_operand_a,
                                           tr::menu_operand_b, tr::menu_threshold, tr::menu_invert};

constexpr void row(coretx::ui::Framebuffer& display, const std::size_t index,
                   const std::size_t selected, const std::size_t first,
                   const std::string_view label) noexcept {
    if ((index < first) || (index >= (first + visible_rows))) {
        return;
    }
    const int y = list_y + static_cast<int>(index - first) * row_height;
    if (index == selected) {
        display.rectangle(0, y - 1, coretx::ui::Framebuffer::width, row_height);
    }
    display.text(1, y, label, index != selected);
}

template <typename Store>
constexpr void model_rows(const Store& store, coretx::ui::Framebuffer& display,
                          const std::size_t selected, const std::size_t first) noexcept {
    for (std::size_t i{first}; i < models::count && i < first + visible_rows; ++i) {
        const auto& entry = store.entries()[i];
        row(display, i, selected, first, "");
        const int y = list_y + static_cast<int>(i - first) * row_height;
        const bool ink = i != selected;
        display.text(0, y, i == store.active() ? "*" : " ", ink);
        display.number(18, y, static_cast<std::int32_t>(i + 1), ink);
        display.text(26, y, entry.present ? entry.name.data() : tr::menu_empty, ink);
    }
}

constexpr void percent(coretx::ui::Framebuffer& display, const int right, const int y,
                       const int value, const bool ink) noexcept {
    display.number(right, y, coretx::ui::detail::to_percent(value, 1000), ink);
}

constexpr void condition(coretx::ui::Framebuffer& display, const int x, const int y,
                         const Condition& condition, const bool ink) noexcept {
    if (!condition.enabled()) {
        return;
    }
    coretx::ui::detail::ConditionLabelBuffer buffer{};
    const auto label = switch_condition_label(condition, buffer);
    const int left = std::min(x, coretx::ui::Framebuffer::width -
                                     static_cast<int>(label.size()) * display.character_width());
    display.text(left, y, label, ink);
}

using coretx::ui::detail::condition_choice;
using coretx::ui::detail::condition_positions;
using coretx::ui::detail::select_condition;

constexpr coretx::ui::detail::SwitchChoices
switch_choices(const Diagnostics& diagnostics, const std::uint32_t multiswitch = 0) noexcept {
    coretx::ui::detail::SwitchChoices choices{
        condition_switch_mask(diagnostics.analog_mask(), diagnostics.switch_mask()),
        diagnostics.six_mask(), 0, multiswitch, 0, true};
    for (std::size_t i{0}; i < switch_count; ++i) {
        if ((i >= physical_switch_count) || diagnostics.three_position(i)) {
            choices.middle |= 1U << i;
        }
    }
    for (std::size_t i{0}; i < logical_switch_count; ++i) {
        if (diagnostics.model().logical_switches[i].function != LogicalFunction::disabled) {
            choices.logical |= logical_bit(i);
        }
    }
    return choices;
}

// MultiSwitch button conditions are limited to physical and logical switches.
constexpr int change_condition(const int choice, const int direction,
                               const Diagnostics& diagnostics, const bool dashboard = false) noexcept {
    return coretx::ui::detail::step_condition(choice, direction, switch_choices(diagnostics),
                                              dashboard ? condition_count + 1
                                                        : switch_count + logical_switch_count);
}
} // namespace menu_detail

template <typename CrsfModules = std::tuple<>> class Menu {
    static constexpr auto& auxiliary_crsf = menu_detail::auxiliary_crsf_settings<CrsfModules>;
    static constexpr auto voltage_links = std::tuple_size_v<CrsfModules>;
    static constexpr bool rx_voltage_menu = features::x9e && features::crsf && voltage_links > 0;
    static constexpr auto channel_block_links = std::min(voltage_links, crsf_channel_block_link_count);
    static constexpr bool channel_block_menu = features::crsf && channel_block_links != 0;
  public:
    static constexpr auto rx_voltage_row = menu_detail::channel_block_row + channel_block_menu;
    static constexpr auto multiswitch_row = rx_voltage_row + rx_voltage_menu;
    static constexpr auto dashboard_row = multiswitch_row + features::multiswitch;
    static constexpr auto output_dashboard_row = dashboard_row + 1;
    static constexpr auto telemetry_row = output_dashboard_row + features::output_names;
    static constexpr auto crsf_dashboard_row = telemetry_row + features::telemetry_dashboard;
    static constexpr auto switch_labels_row = crsf_dashboard_row + features::crsf;
    static constexpr auto elrs_bind_dashboard_row = switch_labels_row + features::switch_labels;
    static constexpr auto review_row = elrs_bind_dashboard_row + features::elrs_bind_manager;
    static constexpr std::size_t crsf_config_row =
        menu_detail::first_auxiliary_crsf_row + 2 * auxiliary_crsf.size();
    static constexpr std::size_t bluetooth_row = crsf_config_row + features::crsf;
    static constexpr std::size_t bluetooth_baud_row = bluetooth_row + 1;
    static constexpr std::size_t trim_beep_row = bluetooth_row + (features::bluetooth ? 2U : 0U);
    static constexpr std::size_t backlight_row = trim_beep_row + 1;
    static constexpr auto top_hf_reset_row = review_row + 1;
    static constexpr auto top_rssi_row = top_hf_reset_row + 1;
    static constexpr auto top_operation_reset_row = backlight_row + 1;
    static constexpr auto top_battery_warning_row = top_operation_reset_row + 1;
    static constexpr auto top_battery_full_row = top_battery_warning_row + 1;

  private:
    [[nodiscard]] static constexpr bool auxiliary_crsf_row(const std::size_t row) noexcept {
        return row >= menu_detail::first_auxiliary_crsf_row && row < crsf_config_row;
    }
    [[nodiscard]] static constexpr std::size_t auxiliary_crsf_index(const std::size_t row) noexcept {
        return (row - menu_detail::first_auxiliary_crsf_row) / 2;
    }
    [[nodiscard]] static constexpr bool auxiliary_crsf_baud(const std::size_t row) noexcept {
        return (row - menu_detail::first_auxiliary_crsf_row) % 2 != 0;
    }
    [[nodiscard]] static constexpr bool external_crsf_enabled(const InputSetup& setup) noexcept {
        return setup.external_module || std::ranges::any_of(auxiliary_crsf, [&](const auto& link) {
            return setup.*link.enabled;
        });
    }

  public:
    [[nodiscard]] constexpr bool visible() const noexcept {
        return screen_ != MenuScreen::dashboard;
    }
    [[nodiscard]] constexpr MenuScreen screen() const noexcept { return screen_; }
    [[nodiscard]] constexpr bool pending_model_edit() const noexcept {
        return (screen_ == MenuScreen::editor) && editor_.editing();
    }
    [[nodiscard]] constexpr bool editing() const noexcept {
        return editing_ || pending_model_edit();
    }
    constexpr void set_top_battery(const x9e::BatterySetup setup) noexcept requires(features::x9e) {
        top_battery_ = setup;
    }
    [[nodiscard]] constexpr x9e::BatterySetup requested_top_battery() const noexcept
        requires(features::x9e) {
        auto setup = top_battery_;
        (selected_ == top_battery_warning_row ? setup.warning : setup.full) =
            static_cast<std::uint8_t>(draft_value_);
        return setup;
    }
    [[nodiscard]] constexpr auto top_deleted_slot() const noexcept { return model_slot_; }
    [[nodiscard]] constexpr RadioOutput requested_output() const noexcept {
        return static_cast<RadioOutput>(draft_value_);
    }
    [[nodiscard]] constexpr afhds2a::ChannelMode requested_format() const noexcept {
        return static_cast<afhds2a::ChannelMode>(draft_value_);
    }
    [[nodiscard]] constexpr afhds2a::ReceiverOutput requested_receiver_output() const noexcept {
        return static_cast<afhds2a::ReceiverOutput>(draft_value_);
    }
    [[nodiscard]] constexpr std::uint8_t requested_baud() const noexcept {
        return static_cast<std::uint8_t>(draft_value_);
    }
    [[nodiscard]] constexpr std::size_t requested_auxiliary_crsf() const noexcept {
        return auxiliary_crsf_index(selected_);
    }
    [[nodiscard]] constexpr bool requested_auxiliary_crsf_baud() const noexcept {
        return auxiliary_crsf_baud(selected_);
    }
    [[nodiscard]] constexpr std::size_t changed_rx_voltage_link() const noexcept {
        return selected_ / 2;
    }
    [[nodiscard]] constexpr std::uint8_t requested_backlight_timeout() const noexcept {
        return static_cast<std::uint8_t>(draft_value_);
    }
    [[nodiscard]] constexpr bool requested_module_positive() const noexcept {
        return draft_value_ != 0;
    }
    constexpr void open(const MenuScreen screen = MenuScreen::root) noexcept {
        screen_ = screen;
        selected_ = 0;
        notice_ = nullptr;
    }

  private:
    template <typename Store>
    constexpr MenuCommand handle_switch_labels(const Key key, Store& store, Diagnostics& diagnostics,
                                               const RadioOutput output) noexcept {
        if (!store.editable() || store.busy()) {
            editing_ = false;
            notice_ = store.message();
            return {};
        }
        auto& model = store.data().model;
        auto& settings = model.switch_labels;
        const SwitchLabelUsage usage{model, diagnostics};
        const auto count = usage.size();
        if (selected_ > count) {
            selected_ = 0;
            editing_ = false;
        }
        std::size_t label_key = settings.position_text.size();
        std::string_view current;
        if constexpr (features::switch_label_text_editor) {
            usage.visit([&](const auto row, const auto input, const auto position, const bool locked) {
                if (row + 1 == selected_ && !locked) {
                    label_key = SwitchLabels::key(input, position);
                    current = usage.display_text(model, input, position, false);
                }
            });
        }
        if (label_key == settings.position_text.size()) editing_ = false;
        if (!editing_) {
            if (key == Key::ok && selected_ == 0) {
                if (output != RadioOutput::off) {
                    notice_ = coretx::ui::tr::menu_rf_off;
                    return {};
                }
                settings.enabled = !settings.enabled;
                if (!store.save()) {
                    settings.enabled = !settings.enabled;
                    notice_ = store.message();
                }
                diagnostics.constrain_page();
            } else if constexpr (features::switch_label_text_editor) {
                if (key == Key::ok && label_key < settings.position_text.size()) {
                    multiswitch_label_.fill(' ');
                    std::ranges::transform(current, multiswitch_label_.begin(),
                                           [](char ch) { return ch == '\0' ? ' ' : ch; });
                    multiswitch_cursor_ = 0;
                    editing_ = true;
                } else {
                    move_selection(key, 1 + count);
                }
            }
        } else if constexpr (features::switch_label_text_editor) {
            if (key == Key::ok) {
                multiswitch_cursor_ = static_cast<std::uint8_t>(
                    (multiswitch_cursor_ + 1) % multiswitch_label_.size());
            } else if (key == Key::up || key == Key::down) {
                menu_detail::change_label_character(multiswitch_label_[multiswitch_cursor_],
                                                    key == Key::up);
            } else if (key == Key::ok_long) {
                auto& label = settings.position_text[label_key];
                const auto old = label;
                const auto text = switch_label_text(multiswitch_label_);
                label = {};
                std::ranges::copy(text, label.begin());
                if (!store.save()) {
                    label = old;
                    notice_ = store.message();
                } else {
                    editing_ = false;
                }
            }
        }
        return {};
    }

  public:
    constexpr void model_changed(const std::size_t index) noexcept {
        if (screen_ == MenuScreen::models) {
            selected_ = index;
        }
    }

    template <typename Store>
    [[nodiscard]] constexpr TextInput text_input(const Store& store) const noexcept;
    template <typename Store>
    constexpr const char* submit_text(const std::string_view text, Store& store,
                                      Diagnostics& diagnostics, const RadioOutput output) noexcept;
    template <typename Store>
    [[nodiscard]] coretx::ui::ValueInput
    value_input(const Store& store, const Diagnostics& diagnostics, const RadioOutput output) const;
    template <typename Store>
    const char* prepare_value(const std::int64_t value, Store& store, Diagnostics& diagnostics,
                              const RadioOutput output);
    [[nodiscard]] bool value_needs_confirmation() const noexcept;
    [[nodiscard]] const char* value_notice() const noexcept;

    template <typename Store>
    constexpr MenuCommand handle(const Key key, Store& store, Diagnostics& diagnostics,
                                 const RadioOutput output) noexcept {
        const auto choices =
            menu_detail::switch_choices(diagnostics, multiswitch_mask(diagnostics.model()));
        editor_.set_sources(diagnostics.analog_mask(), diagnostics.switch_mask(),
                            choices.six_position, choices.multiswitch, choices.middle);
        if constexpr (features::web_input_help) {
            editor_.set_switch_names(switch_names);
        }
        can_initialize_ = store.can_initialize();
        if (key == Key::none) {
            return {};
        }
        auto& model = store.data().model;
        if (key == Key::cancel_long) {
            if (editor_.editing()) {
                editor_.handle(coretx::ui::Key::back, model);
            }
            diagnostics.refresh_model();
            screen_ = MenuScreen::dashboard;
            editing_ = false;
            return {};
        }
        if (key == Key::cancel) {
            if (screen_ == MenuScreen::rename_output) {
                screen_ = MenuScreen::editor;
            } else if (screen_ == MenuScreen::editor) {
                if (editor_.editing() || (editor_.dialog() != coretx::ui::Dialog::none)) {
                    editor_.handle(coretx::ui::Key::back, model);
                    diagnostics.refresh_model();
                } else if (details_) {
                    details_ = false;
                } else if (editor_.page() == coretx::ui::Page::curves) {
                    screen_ = MenuScreen::curves;
                    selected_ = editor_.selected_curve();
                } else if (features::tankmix && (editor_.page() == coretx::ui::Page::tank)) {
                    screen_ = MenuScreen::setup;
                    selected_ = menu_detail::tank_row;
                } else {
                    screen_ = MenuScreen::setup;
                    selected_ = editor_.page() == coretx::ui::Page::inputs ? menu_detail::inputs_row
                                : editor_.page() == coretx::ui::Page::mixes ? menu_detail::mixes_row
                                                                         : menu_detail::outputs_row;
                }
            } else if (editing_) {
                if (screen_ == MenuScreen::logical_editor) {
                    logical_draft_ = logical_saved_field_;
                }
                editing_ = false;
            } else if (screen_ == MenuScreen::logical_editor) {
                screen_ = MenuScreen::logical_switches;
                selected_ = logical_slot_;
            } else if (features::multiswitch && screen_ == MenuScreen::multiswitch_button) {
                screen_ = MenuScreen::multiswitch_page;
                selected_ = multiswitch_button_ + 1;
            } else if (features::multiswitch && screen_ == MenuScreen::multiswitch_page) {
                screen_ = MenuScreen::multiswitch;
                selected_ = multiswitch_slot_;
            } else {
                const bool from_model_actions = screen_ == MenuScreen::model_actions;
                screen_ =
                    screen_ == MenuScreen::root            ? MenuScreen::dashboard
                    : screen_ == MenuScreen::model_actions ? MenuScreen::models
                    : screen_ == MenuScreen::reset_top_operation ? MenuScreen::radio
                    : (screen_ == MenuScreen::rename) || (screen_ == MenuScreen::delete_model) ||
                            (screen_ == MenuScreen::initialize_models)
                        ? MenuScreen::model_actions
                    : (screen_ == MenuScreen::rf) || (screen_ == MenuScreen::dashboard_channels) ||
                            (screen_ == MenuScreen::logical_switches) ||
                            (screen_ == MenuScreen::multiswitch) ||
                            (screen_ == MenuScreen::trims) || (screen_ == MenuScreen::curves) ||
                            (screen_ == MenuScreen::model_review) || (screen_ == MenuScreen::rx_voltage) ||
                            (screen_ == MenuScreen::reset_top_hf) ||
                            (features::switch_labels && screen_ == MenuScreen::switch_labels) ||
                            (channel_block_menu && screen_ == MenuScreen::crsf_channel_blocks)
                        ? MenuScreen::setup
                        : MenuScreen::root;
                selected_ = from_model_actions ? model_slot_ : 0;
            }
            notice_ = nullptr;
            return {};
        }
        notice_ = nullptr;
        if constexpr (features::switch_labels) {
            if (screen_ == MenuScreen::switch_labels) {
                return handle_switch_labels(key, store, diagnostics, output);
            }
        }
        if (channel_block_menu && screen_ == MenuScreen::crsf_channel_blocks) {
            if (key == Key::ok && output != RadioOutput::off) {
                editing_ = false;
                notice_ = coretx::ui::tr::menu_rf_off;
                return {};
            }
            if (!store.editable() || store.busy()) {
                notice_ = store.message();
                return {};
            }
            auto& upper = model.crsf_channel_blocks()[selected_];
            if (key == Key::ok) {
                if (!editing_) {
                    draft_value_ = upper;
                    editing_ = true;
                } else {
                    const bool next = draft_value_ != 0;
                    if (next != upper) {
                        upper = next;
                        if (!store.save()) {
                            upper = !next;
                            const auto message = store.message();
                            notice_ = message ? message : coretx::ui::tr::bad_request;
                            return {};
                        }
                    }
                    editing_ = false;
                }
            } else if (editing_ && (key == Key::up || key == Key::down)) {
                draft_value_ = key == Key::up;
            } else if (!editing_) {
                move_selection(key, channel_block_links);
            }
            return {};
        }
        if (rx_voltage_menu && screen_ == MenuScreen::rx_voltage) {
            if (store.busy() || !store.editable()) {
                notice_ = store.message();
                return {};
            }
            const auto link = selected_ / 2;
            const bool id_field = selected_ % 2 != 0;
            const auto old = model.rx_voltage(link);
            if (!editing_) {
                if (key == Key::ok) {
                    if (!id_field || old.source != RxVoltageSource::automatic) {
                        draft_value_ = id_field ? old.instance : static_cast<int>(old.source);
                        editing_ = true;
                    }
                } else {
                    move_selection(key, voltage_links * 2);
                }
            } else if (key == Key::up || key == Key::down) {
                const int maximum = !id_field ? static_cast<int>(RxVoltageSource::cells_minimum)
                                    : old.source == RxVoltageSource::battery ? 255 : 127;
                draft_value_ = std::clamp(draft_value_ + (key == Key::up ? 1 : -1), 0, maximum);
            } else if (key == Key::ok) {
                auto selection = old;
                if (id_field) {
                    selection.instance = static_cast<std::uint8_t>(draft_value_);
                } else {
                    selection.source = static_cast<RxVoltageSource>(draft_value_);
                    if (!valid_rx_voltage(selection.source, selection.instance)) {
                        selection.instance = 0;
                    }
                }
                if (selection != old) {
                    model.set_rx_voltage(link, selection);
                    if (!store.save()) {
                        model.set_rx_voltage(link, old);
                        notice_ = store.message();
                        return {};
                    }
                }
                editing_ = false;
                return selection != old ? MenuCommand::rx_voltage_changed : MenuCommand::none;
            }
            return {};
        }
        if (screen_ == MenuScreen::trims) {
            if (!store.editable()) {
                notice_ = store.message();
                return {};
            }
            const auto physical = input_profile.trim_buttons ? selected_ / 2 : selected_;
            const bool mode = input_profile.trim_buttons && ((selected_ % 2) == 0);
            const auto axis = trim_axis(diagnostics.setup(), physical);
            if (axis == trim_count) {
                notice_ = coretx::ui::tr::inputs_invalid;
                return {};
            }
            if (!editing_) {
                if (key == Key::ok) {
                    if (features::secure_ui && mode && (output != RadioOutput::off)) {
                        notice_ = coretx::ui::tr::menu_rf_off;
                        return {};
                    }
                    draft_value_ =
                        mode ? static_cast<int>(
                                   (static_cast<unsigned>(model.trim_switches) >> physical) & 1U)
                             : model.trims[axis].value();
                    editing_ = true;
                } else {
                    move_selection(key, input_profile.trim_buttons ? (trim_count * 2) : trim_count);
                }
            } else if ((key == Key::up) || (key == Key::down)) {
                draft_value_ = std::clamp(draft_value_ + (key == Key::up ? 1 : -1),
                                          mode ? 0 : int{TrimSteps::minimum},
                                          mode ? 1 : int{TrimSteps::maximum});
            } else if (key == Key::ok) {
                const auto old_modes = model.trim_switches;
                const auto old_value = model.trims[axis];
                if (mode) {
                    model.trim_switches = static_cast<std::uint8_t>(
                        (model.trim_switches & ~(1U << physical)) |
                        (static_cast<unsigned>(draft_value_) << physical));
                } else {
                    (void)model.trims[axis].try_set(draft_value_);
                }
                if (!store.save()) {
                    model.trim_switches = old_modes;
                    model.trims[axis] = old_value;
                    notice_ = store.message();
                } else {
                    editing_ = false;
                }
                diagnostics.refresh_model();
            }
            return {};
        }
        if (features::multiswitch &&
            (screen_ == MenuScreen::multiswitch || screen_ == MenuScreen::multiswitch_page ||
             screen_ == MenuScreen::multiswitch_button)) {
            if (store.busy() || !store.editable()) {
                notice_ = store.message();
                return {};
            }
            if (screen_ == MenuScreen::multiswitch) {
                if ((key == Key::ok) && (selected_ == multiswitch_page_count)) {
                    const bool old = model.multiswitch_beep;
                    model.multiswitch_beep = !old;
                    if (!store.save()) {
                        model.multiswitch_beep = old;
                        notice_ = store.message();
                    }
                } else if (key == Key::ok) {
                    multiswitch_slot_ = static_cast<std::uint8_t>(selected_);
                    selected_ = 0;
                    screen_ = MenuScreen::multiswitch_page;
                } else {
                    move_selection(key, row_count());
                }
                return {};
            }
            auto& page = model.multiswitch[multiswitch_slot_];
            if (!editing_) {
                if (key != Key::ok) {
                    move_selection(key, row_count());
                    return {};
                }
                if ((screen_ == MenuScreen::multiswitch_page) && (selected_ > 0) &&
                    (selected_ <= multiswitch_function_count)) {
                    multiswitch_button_ = static_cast<std::uint8_t>(selected_ - 1);
                    screen_ = MenuScreen::multiswitch_button;
                    selected_ = 0;
                    return {};
                }
                editing_ = true;
                multiswitch_control_ = page.controls[multiswitch_button_];
                if (screen_ == MenuScreen::multiswitch_page) {
                    draft_value_ = selected_ == 0 ? page.address : static_cast<int>(page.layout);
                } else if (selected_ == 0) {
                    multiswitch_label_ = page.labels[multiswitch_button_];
                    multiswitch_cursor_ = 0;
                } else if (selected_ == 1) {
                    draft_value_ = static_cast<int>(
                        (static_cast<unsigned>(page.momentary) >> multiswitch_button_) & 1U);
                } else if (selected_ == 2) {
                    draft_value_ = multiswitch_control_.output();
                } else if (selected_ == 3) {
                    draft_value_ = multiswitch_control_.address();
                } else {
                    draft_value_ = menu_detail::condition_choice(multiswitch_control_.condition());
                }
                return {};
            }
            const bool text = (screen_ == MenuScreen::multiswitch_button) && (selected_ == 0);
            if (text && (key == Key::ok)) {
                multiswitch_cursor_ = static_cast<std::uint8_t>((multiswitch_cursor_ + 1) %
                                                                multiswitch_label_.size());
                return {};
            }
            if ((key == Key::up) || (key == Key::down)) {
                const int direction = key == Key::up ? 1 : -1;
                if (text) {
                    menu_detail::change_label_character(multiswitch_label_[multiswitch_cursor_],
                                                        key == Key::up);
                } else if ((screen_ == MenuScreen::multiswitch_button) && (selected_ == 4)) {
                    draft_value_ =
                        menu_detail::change_condition(draft_value_, direction, diagnostics);
                } else {
                    const bool layout =
                        (screen_ == MenuScreen::multiswitch_page) && (selected_ != 0);
                    const bool address =
                        ((screen_ == MenuScreen::multiswitch_page) && !layout) ||
                        ((screen_ == MenuScreen::multiswitch_button) && (selected_ == 3));
                    draft_value_ = std::clamp(draft_value_ + direction, address ? -1 : 0,
                                              address          ? 255
                                              : layout         ? 2
                                              : selected_ == 2 ? 7
                                                               : 1);
                }
                return {};
            }
            if ((text && (key == Key::ok_long)) || (!text && (key == Key::ok))) {
                const auto old = page;
                if (text) {
                    page.labels[multiswitch_button_] = multiswitch_label_;
                } else if (screen_ == MenuScreen::multiswitch_page) {
                    if (selected_ == 0) {
                        page.address = static_cast<std::int16_t>(draft_value_);
                    } else {
                        page.layout = static_cast<MultiSwitchLayout>(draft_value_);
                    }
                } else if (selected_ == 1) {
                    const auto bit = static_cast<std::uint8_t>(1U << multiswitch_button_);
                    page.momentary = static_cast<std::uint8_t>((page.momentary & ~bit) |
                                                               (draft_value_ != 0 ? bit : 0U));
                } else {
                    auto& control = page.controls[multiswitch_button_];
                    const bool valid = [this, &control] {
                        if (selected_ == 2) {
                            return control.set_output(static_cast<std::uint8_t>(draft_value_));
                        }
                        if (selected_ == 3) {
                            return control.set_address(draft_value_);
                        }
                        return control.set_condition(menu_detail::select_condition(draft_value_));
                    }();
                    if (!valid) {
                        page = old;
                        notice_ = coretx::ui::tr::multiswitch_invalid;
                        return {};
                    }
                }
                if (const auto status = coretx::validate(diagnostics.model()); !status) {
                    page = old;
                    notice_ = status.code == ErrorCode::multiswitch_duplicate
                                  ? coretx::ui::tr::multiswitch_duplicate
                                  : coretx::ui::tr::multiswitch_invalid;
                    return {};
                }
                if (!store.save()) {
                    page = old;
                    notice_ = store.message();
                } else {
                    editing_ = false;
                }
                diagnostics.constrain_page();
                diagnostics.refresh_model();
            }
            return {};
        }
        if ((screen_ == MenuScreen::dashboard_channels) ||
            (screen_ == MenuScreen::logical_switches) || (screen_ == MenuScreen::logical_editor)) {
            if (store.busy() || !store.editable()) {
                notice_ = store.message();
                return {};
            }
            if (screen_ == MenuScreen::dashboard_channels) {
                if (editing_) {
                    if ((key == Key::up) || (key == Key::down)) {
                        draft_value_ = std::clamp(draft_value_ + (key == Key::up ? 1 : -1), 0,
                                                  static_cast<int>(channel_count));
                    } else if (key == Key::ok) {
                        const auto old = model.dashboard_channels[selected_];
                        model.dashboard_channels[selected_] =
                            static_cast<std::uint8_t>(draft_value_);
                        if (!store.save()) {
                            model.dashboard_channels[selected_] = old;
                            notice_ = store.message();
                        } else {
                            editing_ = false;
                        }
                        diagnostics.refresh_model();
                    }
                } else if (key == Key::ok) {
                    draft_value_ = model.dashboard_channels[selected_];
                    editing_ = true;
                } else {
                    move_selection(key, model.dashboard_channels.size());
                }
            } else if (screen_ == MenuScreen::logical_switches) {
                if (key == Key::ok) {
                    logical_slot_ = selected_;
                    logical_draft_ = model.logical_switches[selected_];
                    screen_ = MenuScreen::logical_editor;
                    selected_ = 0;
                    editing_ = false;
                } else {
                    move_selection(key, logical_switch_count);
                }
            } else if (key == Key::ok_long) {
                const auto old = model.logical_switches[logical_slot_];
                model.logical_switches[logical_slot_] = logical_draft_;
                if (const auto status = coretx::validate(model); !status || !store.save()) {
                    model.logical_switches[logical_slot_] = old;
                    notice_ = !status ? coretx::error_message(status.code) : store.message();
                } else {
                    screen_ = MenuScreen::logical_switches;
                    selected_ = logical_slot_;
                    editing_ = false;
                }
                diagnostics.refresh_model();
            } else if (key == Key::ok) {
                if (!editing_) {
                    logical_saved_field_ = logical_draft_;
                }
                editing_ = !editing_;
            } else if (editing_) {
                if ((key == Key::up) || (key == Key::down)) {
                    change_logical(
                        key == Key::up ? 1 : -1,
                        menu_detail::switch_choices(diagnostics, multiswitch_mask(model)),
                        diagnostics);
                }
            } else {
                move_selection(key, menu_detail::logical_fields.size());
            }
            return {};
        }
        if (screen_ == MenuScreen::editor) {
            if ((store.busy() && (!editor_.editing() || store.owns_memory())) ||
                !store.editable()) {
                notice_ = store.message();
                return {};
            }
            if ((editor_.page() == coretx::ui::Page::curves) ||
                (features::tankmix && (editor_.page() == coretx::ui::Page::tank))) {
                editor_.handle(
                    key == Key::up
                        ? (editor_.editing() ? coretx::ui::Key::right : coretx::ui::Key::up)
                    : key == Key::down
                        ? (editor_.editing() ? coretx::ui::Key::left : coretx::ui::Key::down)
                    : key == Key::ok                              ? coretx::ui::Key::enter
                    : (key == Key::ok_long) && !editor_.editing() ? coretx::ui::Key::right
                                                                  : coretx::ui::Key::none,
                    model);
            } else if (features::output_names && key == Key::ok_long && !details_ &&
                       editor_.page() == coretx::ui::Page::outputs) {
                name_.fill(' ');
                name_.back() = '\0';
                const auto name = output_name_text(model.output_names[editor_.selected_row(model)]);
                std::ranges::copy(name, name_.begin());
                selected_ = 0;
                screen_ = MenuScreen::rename_output;
            } else if ((key == Key::ok_long) && !details_) {
                editor_.handle(coretx::ui::Key::menu, model);
            } else if (editor_.dialog() != coretx::ui::Dialog::none) {
                editor_.handle(key == Key::up     ? coretx::ui::Key::up
                               : key == Key::down ? coretx::ui::Key::down
                               : key == Key::ok   ? coretx::ui::Key::enter
                                                  : coretx::ui::Key::none,
                               model);
            } else if (details_) {
                editor_.handle(key == Key::up     ? (editor_.editing() ? coretx::ui::Key::right
                                                                       : coretx::ui::Key::left)
                               : key == Key::down ? (editor_.editing() ? coretx::ui::Key::left
                                                                       : coretx::ui::Key::right)
                               : key == Key::ok   ? coretx::ui::Key::enter
                                                  : coretx::ui::Key::none,
                               model);
            } else if (key == Key::ok) {
                if ((editor_.page() == coretx::ui::Page::outputs) ||
                    (!model.inputs.empty() && (editor_.page() == coretx::ui::Page::inputs)) ||
                    (!model.mixes.empty() && (editor_.page() == coretx::ui::Page::mixes))) {
                    details_ = true;
                }
            } else {
                editor_.handle(key == Key::up     ? coretx::ui::Key::up
                               : key == Key::down ? coretx::ui::Key::down
                                                  : coretx::ui::Key::none,
                               model);
            }
            diagnostics.refresh_model();
            if (editor_.take_changed() && !store.save()) {
                notice_ = store.message();
            }
            return {};
        }
        if (screen_ == MenuScreen::rename || screen_ == MenuScreen::rename_output) {
            constexpr auto alphabet = menu_detail::name_characters;
            const bool output_name = screen_ == MenuScreen::rename_output;
            const auto length = output_name ? output_name_length : name_.size() - 1;
            if (key == Key::ok) {
                selected_ = (selected_ + 1) % length;
            } else if ((key == Key::up) || (key == Key::down)) {
                const auto found = alphabet.find(name_[selected_]);
                const auto index = ((found == std::string_view::npos ? 0 : found) +
                                    (key == Key::up ? 1 : alphabet.size() - 1)) %
                                   alphabet.size();
                name_[selected_] = alphabet[index];
            } else if (key == Key::ok_long) {
                if (output_name) {
                    const auto slot = editor_.selected_row(model);
                    const auto previous = model.output_names[slot];
                    OutputName name{};
                    std::ranges::copy_n(name_.begin(), output_name_length, name.begin());
                    std::ranges::fill(std::span{name}.subspan(output_name_text(name).size()), '\0');
                    model.set_output_name(slot, name);
                    if (name == previous || store.save()) {
                        screen_ = MenuScreen::editor;
                        notice_ = nullptr;
                    } else {
                        model.set_output_name(slot, previous);
                        notice_ = store.message();
                    }
                    return {};
                }
                for (auto i{name_.size() - 1}; i > 0; --i) {
                    if ((name_[i - 1] != ' ') && (name_[i - 1] != 0)) {
                        break;
                    }
                    name_[i - 1] = 0;
                }
                if (store.rename(model_slot_, name_)) {
                    screen_ = MenuScreen::models;
                    selected_ = model_slot_;
                } else {
                    notice_ = store.message();
                }
            }
            return {};
        }
        const bool show_rf_bind = menu_detail::bind_available(store.data().radio.output);
        const auto arming_row = menu_detail::arming_mode_row(show_rf_bind);
        if (features::crsf && screen_ == MenuScreen::rf &&
            (selected_ == arming_row || selected_ == arming_row + 1)) {
            if (output != RadioOutput::off) {
                editing_ = false;
                notice_ = coretx::ui::tr::menu_rf_off;
                return {};
            }
            if (!store.editable() || store.busy()) {
                editing_ = false;
                notice_ = store.message();
                return {};
            }
            const bool mode = selected_ == arming_row;
            if (!editing_) {
                if (key == Key::ok) {
                    draft_value_ = mode ? model.elrs_arming.switch_mode
                                        : menu_detail::condition_choice(model.elrs_arming.condition);
                    editing_ = true;
                } else {
                    move_selection(key, row_count(show_rf_bind));
                }
            } else if (key == Key::up || key == Key::down) {
                draft_value_ = mode ? 1 - draft_value_
                    : menu_detail::change_condition(draft_value_, key == Key::up ? 1 : -1,
                                                    diagnostics, true);
            } else if (key == Key::ok) {
                const auto old = model.elrs_arming;
                if (mode) {
                    model.elrs_arming.switch_mode = draft_value_ != 0;
                } else {
                    model.elrs_arming.condition = menu_detail::select_condition(draft_value_);
                }
                if (!store.save()) {
                    model.elrs_arming = old;
                    notice_ = store.message();
                } else {
                    editing_ = false;
                    if (model.elrs_arming.switch_mode && !model.elrs_arming.condition.enabled()) {
                        notice_ = coretx::ui::tr::elrs_arm_switch_missing;
                    }
                }
            }
            return {};
        }
        const bool auxiliary_row = screen_ == MenuScreen::radio && auxiliary_crsf_row(selected_);
        if (auxiliary_row && output != RadioOutput::off && (editing_ || key == Key::ok)) {
            notice_ = coretx::ui::tr::menu_rf_off;
            return {};
        }
        if (editing_) {
            if constexpr (features::x9e) {
                const bool rssi = rx_voltage_menu && screen_ == MenuScreen::setup &&
                                  selected_ == top_rssi_row;
                const bool battery = screen_ == MenuScreen::radio &&
                    (selected_ == top_battery_warning_row || selected_ == top_battery_full_row);
                if (rssi || battery) {
                    if (key == Key::ok) {
                        editing_ = false;
                        if (battery) return MenuCommand::top_battery;
                        const auto previous = model.top_rssi_source();
                        const auto source = static_cast<std::uint8_t>(draft_value_);
                        if (source != previous) {
                            model.set_top_rssi_source(source);
                            if (!store.save()) {
                                model.set_top_rssi_source(previous);
                                notice_ = store.message();
                            }
                        }
                    } else if (key == Key::up || key == Key::down) {
                        const bool full = battery && selected_ == top_battery_full_row;
                        const int minimum = full ? std::max(20, top_battery_.warning + 1) : 0;
                        const int maximum = rssi ? static_cast<int>(channel_block_links) :
                                            full ? x9e::BatterySetup::limit : top_battery_.full - 1;
                        draft_value_ = std::clamp(draft_value_ + (key == Key::up ? 1 : -1),
                                                  minimum, maximum);
                    }
                    return {};
                }
            }
            if ((key == Key::up) || (key == Key::down)) {
                const bool bluetooth_baud = features::bluetooth && (screen_ == MenuScreen::radio) &&
                                            (selected_ == bluetooth_baud_row);
                const bool crsf_baud = (auxiliary_row && auxiliary_crsf_baud(selected_)) ||
                                       (features::crsf && screen_ == MenuScreen::radio &&
                                        selected_ == menu_detail::crsf_baud_row);
                const auto maximum = bluetooth_baud
                                         ? static_cast<int>(bluetooth_baudrates.size() - 1)
                                     : screen_ == MenuScreen::radio && selected_ == backlight_row
                                         ? static_cast<int>(backlight_timeouts.size() - 1)
                                     : crsf_baud
                                         ? static_cast<int>(crsf_selectable_baudrates - 1U)
                                     : screen_ == MenuScreen::rf && selected_ == 0 ? 2
                                                                                   : 1;
                const int minimum = 0;
                draft_value_ += key == Key::up ? 1 : -1;
                if (draft_value_ < minimum) {
                    draft_value_ = maximum;
                }
                if (draft_value_ > maximum) {
                    draft_value_ = minimum;
                }
                if (menu_detail::rf_settings && screen_ == MenuScreen::rf && selected_ == 0) {
                    for (int i{0};
                         (i < 3) &&
                         (((draft_value_ == 1) && !features::a7105) ||
                          ((draft_value_ == 2) &&
                           (!features::crsf || !external_crsf_enabled(diagnostics.input_setup()))));
                         ++i) {
                        draft_value_ = (draft_value_ + (key == Key::up ? 1 : 2)) % 3;
                    }
                }
            } else if (key == Key::ok) {
                editing_ = false;
                if (screen_ == MenuScreen::radio) {
                    if (auxiliary_row) {
                        return MenuCommand::auxiliary_crsf_setting;
                    }
                    if (selected_ == backlight_row) {
                        return MenuCommand::backlight_timeout;
                    }
                    if (features::bluetooth && (selected_ == bluetooth_baud_row)) {
                        return MenuCommand::bluetooth_baud;
                    }
                    if (features::crsf && selected_ == menu_detail::crsf_baud_row) {
                        return MenuCommand::baud;
                    }
                    if (menu_detail::adjustable_module_polarity &&
                        (selected_ == menu_detail::external_module_polarity_row)) {
                        if (output != RadioOutput::off) {
                            notice_ = coretx::ui::tr::menu_rf_off;
                        } else {
                            return MenuCommand::external_module_polarity;
                        }
                    }
                    return {};
                }
                if constexpr (menu_detail::rf_settings) {
                    return selected_ == 0 ? MenuCommand::output
                         : selected_ == 1 ? MenuCommand::format : MenuCommand::receiver_output;
                }
            }
            return {};
        }
        const auto size = row_count(show_rf_bind);
        if ((key == Key::up) && (selected_ > 0)) {
            --selected_;
        } else if ((key == Key::down) && ((selected_ + 1) < size)) {
            ++selected_;
        } else if (screen_ == MenuScreen::models &&
                   (key == Key::ok || key == Key::ok_long || (features::x9e && key == Key::menu))) {
            if constexpr (features::single_model_storage) {
                if (!store.catalog_loaded()) {
                    notice_ = store.message();
                    return {};
                }
            }
            model_slot_ = selected_;
            screen_ = MenuScreen::model_actions;
            selected_ = 0;
        } else if (key == Key::ok) {
            notice_ = nullptr;
            switch (screen_) {
            case MenuScreen::root:
                if constexpr (features::single_model_storage) {
                    if ((selected_ == 0) && (output != RadioOutput::off)) {
                        notice_ = coretx::ui::tr::menu_rf_off;
                        break;
                    }
                }
                screen_ = selected_ == 0   ? MenuScreen::models
                          : selected_ == 1 ? MenuScreen::setup
                                           : MenuScreen::radio;
                selected_ = 0;
                break;
            case MenuScreen::setup:
                if constexpr (features::x9e) {
                    if (selected_ == top_hf_reset_row) {
                        screen_ = MenuScreen::reset_top_hf;
                        selected_ = 0;
                        break;
                    }
                    if (rx_voltage_menu && selected_ == top_rssi_row) {
                        if (store.editable() && !store.busy()) {
                            draft_value_ = model.top_rssi_source();
                            editing_ = true;
                        } else {
                            notice_ = store.message();
                        }
                        break;
                    }
                }
                if (features::output_names && selected_ == output_dashboard_row) {
                    const bool old = model.output_dashboard_enabled();
                    model.set_output_dashboard_enabled(!old);
                    if (!store.save()) {
                        model.set_output_dashboard_enabled(old);
                        notice_ = store.message() ? store.message() : coretx::ui::tr::bad_request;
                    }
                    diagnostics.constrain_page();
                } else if (features::switch_labels && selected_ == switch_labels_row) {
                    screen_ = MenuScreen::switch_labels;
                    selected_ = 0;
                    editing_ = false;
                } else if (channel_block_menu && selected_ == menu_detail::channel_block_row) {
                    screen_ = MenuScreen::crsf_channel_blocks;
                    selected_ = 0;
                    editing_ = false;
                } else if (rx_voltage_menu && selected_ == rx_voltage_row) {
                    screen_ = MenuScreen::rx_voltage;
                    selected_ = 0;
                    editing_ = false;
                } else if (features::telemetry_dashboard && selected_ == telemetry_row) {
                    auto& enabled = model.telemetry_dashboard.enabled;
                    enabled = !enabled;
                    if (!store.save()) {
                        enabled = !enabled;
                        const auto message = store.message();
                        notice_ = message ? message : coretx::ui::tr::bad_request;
                    }
                    diagnostics.constrain_page();
                } else if (features::elrs_bind_manager && selected_ == elrs_bind_dashboard_row) {
                    const bool old = model.elrs_bind_dashboard;
                    model.elrs_bind_dashboard = !old;
                    if (!store.save()) {
                        model.elrs_bind_dashboard = old;
                        notice_ = store.message();
                    }
                    diagnostics.constrain_page();
                } else if (selected_ == review_row) {
                    if (store.data().hardware_revision ==
                        diagnostics.input_setup().hardware_revision) {
                        notice_ = coretx::ui::tr::model_review_done;
                    } else {
                        screen_ = MenuScreen::model_review;
                        selected_ = 0;
                    }
                } else if (features::tankmix && (selected_ == menu_detail::tank_row)) {
                    editor_.open(coretx::ui::Page::tank);
                    screen_ = MenuScreen::editor;
                    details_ = false;
                } else if (selected_ == menu_detail::curves_row) {
                    screen_ = MenuScreen::curves;
                    selected_ = 0;
                } else if (selected_ == menu_detail::trim_row) {
                    screen_ = MenuScreen::trims;
                    selected_ = 0;
                    editing_ = false;
                } else if (features::crsf && selected_ == crsf_dashboard_row) {
                    const bool old = model.crsf_dashboard;
                    model.crsf_dashboard = !old;
                    if (!store.save()) {
                        model.crsf_dashboard = old;
                        notice_ = store.message();
                    }
                    diagnostics.constrain_page();
                } else if (selected_ == menu_detail::inputs_row ||
                           selected_ == menu_detail::mixes_row ||
                           selected_ == menu_detail::outputs_row) {
                    editor_.open(selected_ == menu_detail::inputs_row ? coretx::ui::Page::inputs
                                 : selected_ == menu_detail::mixes_row ? coretx::ui::Page::mixes
                                                                      : coretx::ui::Page::outputs);
                    screen_ = MenuScreen::editor;
                    details_ = false;
                } else if (menu_detail::rf_settings && selected_ == menu_detail::rf_row) {
                    screen_ = MenuScreen::rf;
                    selected_ = 0;
                } else if (selected_ == dashboard_row) {
                    screen_ = MenuScreen::dashboard_channels;
                    selected_ = 0;
                    editing_ = false;
                } else if (selected_ == menu_detail::logical_row) {
                    screen_ = MenuScreen::logical_switches;
                    selected_ = 0;
                    editing_ = false;
                } else if (features::multiswitch && selected_ == multiswitch_row) {
                    screen_ = MenuScreen::multiswitch;
                    selected_ = 0;
                    editing_ = false;
                }
                break;
            case MenuScreen::curves:
                editor_.open_curve(static_cast<std::uint8_t>(selected_));
                screen_ = MenuScreen::editor;
                details_ = false;
                break;
            case MenuScreen::radio:
                if (features::crsf && selected_ == crsf_config_row) {
                    return MenuCommand::crsf_config;
                }
                if (features::secure_ui && (output != RadioOutput::off)) {
                    notice_ = coretx::ui::tr::menu_rf_off;
                    break;
                }
                if (store.busy()) {
                    notice_ = store.message();
                    break;
                }
                if (selected_ == menu_detail::calibration_row) {
                    return MenuCommand::calibrate;
                }
                if (selected_ == menu_detail::input_setup_row) {
                    return MenuCommand::input_setup;
                }
                if (selected_ == trim_beep_row) {
                    return MenuCommand::trim_beep;
                }
                if (selected_ == backlight_row) {
                    draft_value_ = diagnostics.input_setup().backlight_timeout;
                    editing_ = true;
                    break;
                }
                if constexpr (features::x9e) {
                    if (selected_ == top_operation_reset_row) {
                        screen_ = MenuScreen::reset_top_operation;
                        selected_ = 0;
                        break;
                    }
                    if (selected_ == top_battery_warning_row || selected_ == top_battery_full_row) {
                        draft_value_ = selected_ == top_battery_warning_row ?
                                           top_battery_.warning : top_battery_.full;
                        editing_ = true;
                        break;
                    }
                }
                if (features::crsf && selected_ == menu_detail::external_module_row) {
                    if (output == RadioOutput::external) {
                        notice_ = coretx::ui::tr::menu_rf_off;
                        break;
                    }
                    return MenuCommand::external_module;
                }
                if (menu_detail::adjustable_module_polarity &&
                    (selected_ == menu_detail::external_module_polarity_row)) {
                    if (output != RadioOutput::off) {
                        notice_ = coretx::ui::tr::menu_rf_off;
                        break;
                    }
                    draft_value_ = input_profile.external_module_active_high !=
                                   diagnostics.input_setup().external_module_inverted;
                    editing_ = true;
                    break;
                }
                if (features::crsf && selected_ == menu_detail::crsf_baud_row) {
                    if (output != RadioOutput::off) {
                        notice_ = coretx::ui::tr::menu_rf_off;
                        break;
                    }
                    draft_value_ = supported_crsf_baud(diagnostics.input_setup().crsf_baud);
                    editing_ = true;
                    break;
                }
                if (auxiliary_row) {
                    draft_value_ = auxiliary_crsf[auxiliary_crsf_index(selected_)].value(
                        diagnostics.input_setup(), auxiliary_crsf_baud(selected_));
                    editing_ = true;
                    break;
                }
                if (features::bluetooth && (selected_ == bluetooth_row)) {
                    return MenuCommand::bluetooth;
                }
                if (features::bluetooth && (selected_ == bluetooth_baud_row)) {
                    draft_value_ = diagnostics.input_setup().bluetooth_baud;
                    editing_ = true;
                    break;
                }
                break;
            case MenuScreen::rf: {
                if constexpr (!menu_detail::rf_settings) {
                    break;
                }
                const auto field = selected_;
                if (!store.editable() && (field == 0) && (output != RadioOutput::off)) {
                    draft_value_ = 0;
                    return MenuCommand::output;
                }
                if (!store.editable() || (store.busy() && !store.background_loading())) {
                    notice_ = store.message();
                    break;
                }
                const bool bind_row = field == 2 && show_rf_bind;
                if (output != RadioOutput::off && field != 0 && !bind_row &&
                    (features::secure_ui || field >= 2)) {
                    notice_ = coretx::ui::tr::menu_rf_off;
                    break;
                }
                if (bind_row) {
                    return MenuCommand::bind;
                }
                draft_value_ = field == 0
                                   ? static_cast<int>(features::t12 ? output : store.data().radio.output)
                             : field == 1 ? static_cast<int>(store.data().radio.channel_mode)
                                          : static_cast<int>(store.data().radio.receiver_output);
                editing_ = true;
                break;
            }
            case MenuScreen::model_actions:
                if (features::secure_ui && (output != RadioOutput::off)) {
                    notice_ = coretx::ui::tr::menu_rf_off;
                    break;
                }
                if (selected_ == 5) {
                    screen_ = MenuScreen::initialize_models;
                    selected_ = 0;
                } else if (selected_ == 4) {
                    screen_ = MenuScreen::delete_model;
                    selected_ = 0;
                } else if (selected_ == 3) {
                    if (!store.entries()[model_slot_].present) {
                        notice_ = coretx::ui::tr::menu_empty;
                        break;
                    }
                    name_ = store.entries()[model_slot_].name;
                    for (std::size_t i{0}; (i + 1) < name_.size(); ++i) {
                        if (name_[i] == 0) {
                            name_[i] = ' ';
                        }
                    }
                    screen_ = MenuScreen::rename;
                    selected_ = 0;
                } else {
                    const bool done = selected_ == 0 ? store.select(model_slot_)
                                                     : store.create(selected_ == 2, model_slot_);
                    if (done) {
                        screen_ = MenuScreen::models;
                        selected_ = model_slot_;
                    } else {
                        notice_ = store.message();
                    }
                }
                break;
            case MenuScreen::delete_model:
                if (selected_ == 1) {
                    if (store.erase(model_slot_)) {
                        screen_ = MenuScreen::models;
                        selected_ = model_slot_;
                        if constexpr (features::x9e) return MenuCommand::clear_top_hf_slot;
                    } else {
                        notice_ = store.message();
                    }
                } else {
                    screen_ = MenuScreen::model_actions;
                    selected_ = 0;
                }
                break;
            case MenuScreen::initialize_models:
                if (selected_ == 1) {
                    screen_ = MenuScreen::models;
                    selected_ = 0;
                    return MenuCommand::initialize_models;
                }
                screen_ = MenuScreen::model_actions;
                selected_ = 0;
                break;
            case MenuScreen::model_review: {
                const bool confirmed = selected_ == 1;
                screen_ = MenuScreen::setup;
                selected_ = review_row;
                if (confirmed) {
                    return MenuCommand::model_review;
                }
                break;
            }
            case MenuScreen::reset_top_hf:
            case MenuScreen::reset_top_operation: {
                const bool confirmed = selected_ == 1;
                const bool hf = screen_ == MenuScreen::reset_top_hf;
                screen_ = hf ? MenuScreen::setup : MenuScreen::radio;
                selected_ = hf ? top_hf_reset_row : top_operation_reset_row;
                if (confirmed) return hf ? MenuCommand::reset_top_hf : MenuCommand::reset_top_operation;
                break;
            }
            default:
                break;
            }
        }
        return {};
    }

    template <typename Store>
    constexpr void render(const Store& store, const Diagnostics& diagnostics,
                          const RadioOutput output, coretx::ui::Framebuffer& display,
                          const bool binding = false, const bool touch = false) const noexcept {
        namespace tr = coretx::ui::tr;
        using menu_detail::row;
        display.clear();
        display.compact(false);
        display.text(0, 0, title());
        if (screen_ == MenuScreen::logical_editor) {
            coretx::ui::detail::indexed_label(display, 110, 0, "V", logical_slot_, true);
        }
        if ((screen_ == MenuScreen::editor) && (editor_.page() == coretx::ui::Page::curves)) {
            coretx::ui::detail::indexed_label(display, 74, 0, "C", editor_.selected_curve(), true);
            display.text(98, 0, editor_.selected_field() == 0 ? "X %" : "Y %");
        }
        if (features::tankmix && (screen_ == MenuScreen::editor) &&
            (editor_.page() == coretx::ui::Page::tank)) {
            display.small_text(100, 2,
                               tank_reversed(diagnostics.evaluation().frame) ? "REV" : "FWD");
        }
        display.rectangle(0, 10, ui::Framebuffer::width, 1);
        const auto first =
            selected_ >= menu_detail::visible_rows ? selected_ - menu_detail::visible_rows + 1 : 0;
        if (screen_ == MenuScreen::trims) {
            for (std::size_t i{first};
                 (i < row_count()) && (i < (first + menu_detail::visible_rows)); ++i) {
                const auto physical = input_profile.trim_buttons ? i / 2 : i;
                const bool mode = input_profile.trim_buttons && ((i % 2) == 0);
                const auto axis = trim_axis(diagnostics.setup(), physical);
                const int y =
                    menu_detail::list_y + static_cast<int>(i - first) * menu_detail::row_height;
                const bool ink = i != selected_;
                row(display, i, selected_, first, "");
                display.text(1, y, control_names[physical], ink);
                display.text(22, y, mode ? tr::trim_mode : tr::trim_value, ink);
                if (!mode && (axis < trim_count)) {
                    coretx::ui::detail::draw_source(
                        display, 56, y, {SourceKind::analog, static_cast<std::uint8_t>(axis)}, ink,
                        &switch_names);
                }
                const int value =
                    editing_ && (i == selected_) ? draft_value_
                    : mode ? static_cast<int>(
                                 (static_cast<unsigned>(store.data().model.trim_switches) >>
                                  physical) &
                                 1U)
                    : axis < trim_count ? store.data().model.trims[axis].value()
                                        : 0;
                if (mode) {
                    display.text(88, y, value ? tr::trim_switch : tr::menu_trim, ink);
                } else {
                    display.number(ui::Framebuffer::width - 1, y, value, ink);
                }
            }
        } else if (features::multiswitch &&
                   (screen_ == MenuScreen::multiswitch || screen_ == MenuScreen::multiswitch_page ||
                    screen_ == MenuScreen::multiswitch_button)) {
            render_multiswitch_setup(store.data().model, display, first);
        } else if (features::switch_labels && screen_ == MenuScreen::switch_labels) {
            if constexpr (features::switch_labels) {
                const auto& model = store.data().model;
                if (first == 0) {
                    row(display, 0, selected_, first, "Dashboard");
                    display.text(75, menu_detail::list_y,
                                 model.switch_labels.enabled ? tr::menu_yes : tr::menu_no, selected_ != 0);
                }
                if constexpr (features::switch_label_text_editor) {
                    const SwitchLabelUsage usage{model, diagnostics};
                    usage.visit([&](const auto index, const auto input, const auto position, const bool locked) {
                        const auto i = index + 1;
                        if (i < first || i >= first + menu_detail::visible_rows) return;
                        const int y = menu_detail::list_y + static_cast<int>(i - first) * menu_detail::row_height;
                        const bool ink = i != selected_;
                        ui::detail::ConditionLabelBuffer name{};
                        const auto key = switch_condition_label(
                            {true, static_cast<std::uint8_t>(input), position}, name);
                        row(display, i, selected_, first, key);
                        SwitchLabelUsage::Suffix suffix{};
                        display.text(1 + static_cast<int>(key.size()) * display.character_width(), y,
                                     usage.suffix(model, input, position, suffix), ink);
                        const bool editing = editing_ && !ink && !locked;
                        constexpr int text_x = 62;
                        display.text(text_x, y, editing
                                               ? std::string_view{multiswitch_label_.data(), multiswitch_label_.size()}
                                               : usage.display_text(model, input, position, locked), ink);
                        if (locked) display.text(106, y, "MS", ink);
                        if (editing) {
                            display.rectangle(text_x + multiswitch_cursor_ * 6, y + 8, 5, 1, ink);
                        }
                    });
                }
            }
        } else if (screen_ == MenuScreen::editor) {
            render_editor(store.data().model, diagnostics, display);
        } else if (channel_block_menu && screen_ == MenuScreen::crsf_channel_blocks) {
            const auto blocks = store.data().model.crsf_channel_blocks();
            for (std::size_t i = 0; i < channel_block_links; ++i) {
                const int y = menu_detail::list_y + static_cast<int>(i) * menu_detail::row_height;
                const bool ink = i != selected_;
                const bool upper = editing_ && !ink ? draft_value_ != 0 : blocks[i];
                row(display, i, selected_, first, "");
                coretx::ui::detail::indexed_label(display, 1, y, "M", i, ink);
                display.text(25, y, upper ? "CH 17-32" : "CH 1-16", ink);
            }
        } else if (rx_voltage_menu && screen_ == MenuScreen::rx_voltage) {
            constexpr std::array sources{tr::menu_rx_voltage_auto, "BATT",
                                         tr::menu_rx_voltage_sum, tr::menu_rx_voltage_minimum};
            for (auto i = first; i < voltage_links * 2 && i < first + menu_detail::visible_rows; ++i) {
                const int y = menu_detail::list_y + static_cast<int>(i - first) * menu_detail::row_height;
                const bool ink = i != selected_;
                const auto selection = store.data().model.rx_voltage(i / 2);
                const bool preview = editing_ && !ink;
                row(display, i, selected_, first, "");
                coretx::ui::detail::indexed_label(display, 1, y, "M", i / 2, ink);
                if (i % 2 == 0) {
                    const auto source = preview ? static_cast<RxVoltageSource>(draft_value_)
                                                : selection.source;
                    display.text(25, y, sources[static_cast<std::size_t>(source)], ink);
                } else {
                    display.text(25, y, "ID", ink);
                    if (selection.source == RxVoltageSource::automatic) {
                        display.text(59, y, "--", ink);
                    } else {
                        display.number(71, y, preview ? draft_value_ : selection.instance, ink);
                    }
                }
            }
        } else if ((screen_ == MenuScreen::dashboard_channels) ||
                   (screen_ == MenuScreen::logical_switches) ||
                   (screen_ == MenuScreen::logical_editor)) {
            for (std::size_t i{first};
                 (i < row_count()) && (i < (first + menu_detail::visible_rows)); ++i) {
                const int y =
                    menu_detail::list_y + (static_cast<int>(i - first) * menu_detail::row_height);
                const bool ink = i != selected_;
                row(display, i, selected_, first,
                    screen_ == MenuScreen::logical_editor ? menu_detail::logical_fields[i] : "");
                if (screen_ == MenuScreen::dashboard_channels) {
                    display.text(1, y, "BAR", ink);
                    display.number(30, y, static_cast<std::int32_t>(i + 1), ink);
                    const int channel = (editing_ && (i == selected_))
                                            ? draft_value_
                                            : store.data().model.dashboard_channels[i];
                    if (channel == 0) {
                        display.text(111, y, "--", ink);
                    } else {
                        display.text(90, y, "CH", ink);
                        display.number(ui::Framebuffer::width - 1, y, channel, ink);
                    }
                } else if (screen_ == MenuScreen::logical_switches) {
                    coretx::ui::detail::indexed_label(display, 1, y, "V", i, ink);
                    display.text(48, y,
                                 menu_detail::logical_functions[static_cast<std::size_t>(
                                     store.data().model.logical_switches[i].function)],
                                 ink);
                    if constexpr (logical_switch_count > legacy_logical_switch_count) {
                        const auto logical = diagnostics.evaluation().frame.logical;
                        if (diagnostics.output_valid() && (logical.available & logical_bit(i)) != 0) {
                            display.text(121, y, (logical.active & logical_bit(i)) != 0 ? "1" : "0",
                                         ink);
                        }
                    }
                } else {
                    render_logical_field(display, i, y, ink, diagnostics);
                }
            }
        } else if (screen_ == MenuScreen::models) {
            if constexpr (features::single_model_storage) {
                if (!store.catalog_loaded()) {
                    display.text(0, menu_detail::list_y, store.message());
                    return;
                }
            }
            menu_detail::model_rows(store, display, selected_, first);
        } else if (screen_ == MenuScreen::rename || screen_ == MenuScreen::rename_output) {
            const auto name = screen_ == MenuScreen::rename_output
                ? std::string_view{name_.data(), output_name_length}
                : std::string_view{name_.data()};
            display.text(0, 17, name);
            display.rectangle(static_cast<int>(selected_) * 6, 27, 5, 1);
        } else {
            const bool show_rf_bind = menu_detail::bind_available(store.data().radio.output);
            for (std::size_t i{first};
                 (i < row_count(show_rf_bind)) && (i < (first + menu_detail::visible_rows)); ++i) {
                const bool auxiliary_row = screen_ == MenuScreen::radio && auxiliary_crsf_row(i);
                const char* label{};
                if (screen_ == MenuScreen::root) {
                    constexpr std::array labels{tr::menu_models, tr::menu_model_setup,
                                                tr::menu_radio_setup};
                    label = labels[i];
                } else if (screen_ == MenuScreen::setup) {
                    label = features::x9e && i == top_hf_reset_row ? tr::menu_top_hf_reset
                            : rx_voltage_menu && i == top_rssi_row ? tr::menu_top_rssi
                            : features::output_names && i == output_dashboard_row ? tr::menu_outputs_dashboard
                            : features::switch_labels && i == switch_labels_row ? tr::menu_switch_labels
                            : features::elrs_bind_manager && i == elrs_bind_dashboard_row
                                ? tr::menu_elrs_bind_dashboard
                            : channel_block_menu && i == menu_detail::channel_block_row
                                ? tr::menu_crsf_channel_blocks
                            : rx_voltage_menu && i == rx_voltage_row ? tr::menu_rx_voltage
                            : features::telemetry_dashboard && i == telemetry_row
                                ? tr::menu_telemetry_dashboard
                            : i == review_row                                  ? tr::model_review
                            : features::tankmix && (i == menu_detail::tank_row) ? tr::menu_tank
                            : i == menu_detail::curves_row                      ? tr::menu_curves
                            : i == menu_detail::trim_row                        ? tr::menu_trims
                            : i == crsf_dashboard_row && features::crsf
                                ? tr::menu_crsf_dashboard
                            : menu_detail::rf_settings && i == menu_detail::rf_row
                                ? tr::menu_radio_config
                            : i == dashboard_row ? tr::menu_dashboard
                            : i == menu_detail::logical_row   ? tr::menu_logical
                            : features::multiswitch && i == multiswitch_row
                                ? tr::menu_multiswitch
                            : i == menu_detail::inputs_row ? tr::menu_inputs
                            : i == menu_detail::mixes_row  ? tr::menu_mixers
                                                          : tr::menu_outputs;
                } else if (screen_ == MenuScreen::curves) {
                    label = tr::menu_curve;
                } else if (screen_ == MenuScreen::radio) {
                    label = features::x9e && i == top_operation_reset_row ? tr::menu_top_operation_reset
                            : features::x9e && i == top_battery_warning_row ? tr::menu_top_battery_warning
                            : features::x9e && i == top_battery_full_row ? tr::menu_top_battery_full
                            : i == menu_detail::calibration_row ? tr::menu_calibration
                            : i == menu_detail::input_setup_row ? tr::menu_input_setup
                            : i == trim_beep_row                ? tr::menu_trim_beep
                            : features::crsf && i == menu_detail::external_module_row
                                ? (features::pocket ? tr::menu_pocket_module_bay
                                                    : tr::menu_external_module)
                            : menu_detail::adjustable_module_polarity &&
                                  i == menu_detail::external_module_polarity_row
                                ? tr::menu_external_module_polarity
                            : features::crsf && i == menu_detail::crsf_baud_row
                                ? (features::pocket ? "M1: Baud" : tr::menu_baud)
                            : auxiliary_row
                                ? (features::pocket
                                       ? (auxiliary_crsf_baud(i) ? "M2: Baud"
                                                               : tr::menu_pocket_internal_elrs)
                                       : "")
                            : i == backlight_row       ? tr::menu_backlight_timeout
                            : i == bluetooth_row       ? tr::menu_bluetooth
                            : i == bluetooth_baud_row  ? tr::menu_bluetooth_baud
                                                       : tr::menu_crsf_config;
                } else if (screen_ == MenuScreen::model_actions) {
                    constexpr std::array labels{tr::menu_select, tr::menu_new,
                                                tr::menu_copy,   tr::menu_rename,
                                                tr::menu_delete, tr::menu_initialize_models};
                    label = labels[i];
                } else if ((screen_ == MenuScreen::delete_model) ||
                           (screen_ == MenuScreen::initialize_models) ||
                           (screen_ == MenuScreen::reset_top_hf) ||
                           (screen_ == MenuScreen::reset_top_operation) ||
                           (screen_ == MenuScreen::model_review)) {
                    label = i == 0 ? tr::menu_no : tr::menu_yes;
                } else if (menu_detail::rf_settings && screen_ == MenuScreen::rf) {
                    const auto arming_row = menu_detail::arming_mode_row(show_rf_bind);
                    label = features::crsf && i == arming_row ? tr::menu_elrs_arm_mode
                         : features::crsf && i == arming_row + 1 ? tr::menu_elrs_arm_switch
                         : i == 0 ? tr::radio_output : i == 1 ? tr::menu_format
                         : i == 2 && show_rf_bind ? tr::menu_bind : tr::menu_receiver_output;
                }
                if (screen_ == MenuScreen::initialize_models) {
                    display.small_text(0, 36, tr::menu_erase_models);
                }
                if (screen_ == MenuScreen::delete_model) {
                    display.text(0, 36, store.entries()[model_slot_].name.data());
                }
                if (screen_ == MenuScreen::model_review) {
                    display.small_text(0, 34, tr::model_review_question);
                    display.small_text(0, 42, tr::model_review_controls);
                    display.small_text(0, 50, tr::model_review_conditions);
                }
                row(display, i, selected_, first, label ? label : "");
                const int y =
                    menu_detail::list_y + static_cast<int>(i - first) * menu_detail::row_height;
                const bool ink = i != selected_;
                if constexpr (features::x9e) {
                    if (rx_voltage_menu && screen_ == MenuScreen::setup && i == top_rssi_row) {
                        const auto source = editing_ && !ink ? draft_value_ :
                                            store.data().model.top_rssi_source();
                        constexpr std::array names{tr::radio_off, "M1", "M2 (BT)", "M3 (P12)"};
                        const auto index = static_cast<std::size_t>(source);
                        display.text(145, y, names[index < names.size() ? index : 0], ink);
                    }
                    if (screen_ == MenuScreen::radio &&
                        (i == top_battery_warning_row || i == top_battery_full_row)) {
                        const auto value = editing_ && !ink ? draft_value_ :
                            i == top_battery_warning_row ? top_battery_.warning : top_battery_.full;
                        if (value) {
                            display.unsigned_number(163, y, static_cast<unsigned>(value / 10), ink);
                            display.text(165, y, ".", ink);
                            display.unsigned_number(176, y, static_cast<unsigned>(value % 10), ink);
                            display.text(179, y, " V", ink);
                        } else {
                            display.text(145, y, tr::radio_off, ink);
                        }
                    }
                }
                if (screen_ == MenuScreen::curves) {
                    coretx::ui::detail::indexed_label(display, 110, y, "C", i, ink);
                }
                if ((screen_ == MenuScreen::radio) &&
                    ((i == trim_beep_row) ||
                     (features::crsf && i == menu_detail::external_module_row) ||
                     (features::bluetooth && (i == bluetooth_row)))) {
                    const std::string_view value =
                        (i == trim_beep_row ? diagnostics.input_setup().trim_beep
                         : i == bluetooth_row
                             ? diagnostics.input_setup().bluetooth
                             : diagnostics.input_setup().external_module)
                            ? tr::menu_yes
                            : tr::menu_no;
                    display.text(ui::Framebuffer::width - 1 - static_cast<int>(value.size()) * 6,
                                 y, value, ink);
                }
                if (features::bluetooth && (screen_ == MenuScreen::radio) &&
                    (i == bluetooth_baud_row)) {
                    const auto index = editing_ && (selected_ == i)
                                           ? static_cast<std::size_t>(draft_value_)
                                           : diagnostics.input_setup().bluetooth_baud;
                    display.unsigned_number(ui::Framebuffer::width - 1, y,
                                            bluetooth_baudrates[index], ink);
                }
                if (features::crsf && screen_ == MenuScreen::radio && i == menu_detail::crsf_baud_row) {
                    const auto index = editing_ && selected_ == i
                                           ? static_cast<std::size_t>(draft_value_)
                                           : supported_crsf_baud(diagnostics.input_setup().crsf_baud);
                    display.unsigned_number(ui::Framebuffer::width - 1, y,
                                            crsf_baudrates[index].rate, ink);
                }
                if (auxiliary_row) {
                    const auto index = auxiliary_crsf_index(i);
                    const auto& link = auxiliary_crsf[index];
                    const bool baud = auxiliary_crsf_baud(i);
                    if constexpr (!features::pocket) {
                        draw_auxiliary_crsf_label(display, y, index + 2, link.label, baud, ink);
                    }
                    const auto value = editing_ && selected_ == i ? draft_value_
                                       : link.value(diagnostics.input_setup(), baud);
                    if (baud) {
                        display.unsigned_number(ui::Framebuffer::width - 1, y,
                                                crsf_baudrates[static_cast<std::size_t>(value)].rate,
                                                ink);
                    } else {
                        const std::string_view text = value ? tr::menu_yes : tr::menu_no;
                        display.text(ui::Framebuffer::width - 1 - static_cast<int>(text.size()) * 6,
                                     y, text, ink);
                    }
                }
                if ((screen_ == MenuScreen::radio) && (i == backlight_row)) {
                    const auto index = editing_ && selected_ == i
                                           ? static_cast<std::size_t>(draft_value_)
                                           : diagnostics.input_setup().backlight_timeout;
                    if (const auto seconds = backlight_timeouts[index]; seconds != 0) {
                        display.unsigned_number(119, y, seconds, ink);
                        display.text(121, y, "s", ink);
                    } else {
                        const std::string_view value = tr::menu_backlight_always;
                        display.text(ui::Framebuffer::width - 1 - static_cast<int>(value.size()) * 6,
                                     y, value, ink);
                    }
                }
                if (menu_detail::adjustable_module_polarity && (screen_ == MenuScreen::radio) &&
                    (i == menu_detail::external_module_polarity_row)) {
                    const bool positive =
                        editing_ && selected_ == i
                            ? draft_value_ != 0
                            : input_profile.external_module_active_high !=
                                  diagnostics.input_setup().external_module_inverted;
                    display.text(109, y, positive ? "POS" : "NEG", ink);
                }
                if ((screen_ == MenuScreen::setup) && features::crsf &&
                    (i == crsf_dashboard_row)) {
                    const std::string_view value =
                        store.data().model.crsf_dashboard ? tr::menu_yes : tr::menu_no;
                    display.text(ui::Framebuffer::width - 1 - static_cast<int>(value.size()) * 6,
                                 y, value, ink);
                }
                if (screen_ == MenuScreen::setup && features::elrs_bind_manager &&
                    i == elrs_bind_dashboard_row) {
                    const std::string_view value =
                        store.data().model.elrs_bind_dashboard ? tr::menu_yes : tr::menu_no;
                    display.text(ui::Framebuffer::width - 1 - static_cast<int>(value.size()) * 6,
                                 y, value, ink);
                }
                if ((screen_ == MenuScreen::setup) && features::telemetry_dashboard &&
                    i == telemetry_row) {
                    const std::string_view value =
                        store.data().model.telemetry_dashboard.enabled ? tr::menu_yes : tr::menu_no;
                    display.text(ui::Framebuffer::width - 1 - static_cast<int>(value.size()) * 6,
                                 y, value, ink);
                }
                if (screen_ == MenuScreen::setup && features::output_names &&
                    i == output_dashboard_row) {
                    const std::string_view value =
                        store.data().model.output_dashboard_enabled() ? tr::menu_yes : tr::menu_no;
                    display.text(ui::Framebuffer::width - 1 - static_cast<int>(value.size()) * 6,
                                 y, value, ink);
                }
                if ((screen_ == MenuScreen::setup) && (i == review_row)) {
                    const std::string_view status =
                        store.data().hardware_revision ==
                                diagnostics.input_setup().hardware_revision
                            ? tr::model_review_done
                            : tr::model_review_pending;
                    display.text(ui::Framebuffer::width - 1 - static_cast<int>(status.size()) * 6,
                                 y, status, ink);
                }
                if (menu_detail::rf_settings && screen_ == MenuScreen::rf) {
                    const auto field = i;
                    const auto arming_row = menu_detail::arming_mode_row(show_rf_bind);
                    const int value = editing_ && (selected_ == i) ? draft_value_
                                      : features::crsf && field == arming_row
                                          ? static_cast<int>(store.data().model.elrs_arming.switch_mode)
                                      : features::crsf && field == arming_row + 1
                                          ? menu_detail::condition_choice(store.data().model.elrs_arming.condition)
                                      : field == 0 ? static_cast<int>(store.data().radio.output)
                                      : field == 1 ? static_cast<int>(store.data().radio.channel_mode)
                                                   : static_cast<int>(store.data().radio.receiver_output);
                    if (features::crsf && field == arming_row) {
                        const std::string_view text = value ? tr::elrs_arm_switch : "CH5";
                        display.text(ui::Framebuffer::width - static_cast<int>(text.size()) * 6,
                                     y, text, ink);
                    } else if (features::crsf && field == arming_row + 1) {
                        if (value == 0) {
                            const bool missing = store.data().model.elrs_arming.switch_mode;
                            display.text(ui::Framebuffer::width - (missing ? 18 : 12), y,
                                         missing ? "--!" : "--", ink);
                        } else {
                            menu_detail::condition(display, 98, y,
                                                   menu_detail::select_condition(value), ink);
                        }
                    } else if (field == 0) {
                        const std::string_view backend =
                            value == 0   ? tr::radio_off
                            : value == 1 ? (output == RadioOutput::off ? "AFHDS2A OFF" : "AFHDS2A")
                                         : (output == RadioOutput::off ? "CRSF OFF" : "CRSF");
                        display.text(ui::Framebuffer::width - static_cast<int>(backend.size()) * 6,
                                     y, backend, ink);
                    } else if (field == 1) {
                        display.text(98, y, value == 0 ? "14 RC" : "16 RC", ink);
                    } else if (field == 2 && show_rf_bind) {
                        if (binding) display.small_text(96, y + 2, tr::radio_binding, ink);
                    } else {
                        display.text(98, y, value == 0 ? "i-BUS" : "S.BUS", ink);
                    }
                }
            }
        }
        const bool managed = features::tankmix && (screen_ == MenuScreen::editor) &&
                             editor_.managed_mix(store.data().model);
        if (managed) {
            const auto selected = editor_.selected_row(store.data().model);
            const auto& line = store.data().model.mixes[selected];
            display.small_text(0, 52, menu_detail::tank_label(line.role));
            display.small_text(
                104, 52, diagnostics.evaluation().frame.active_mix_lines[selected] ? "ON" : "OFF");
        } else {
            display.small_text(0, 52,
                               (screen_ == MenuScreen::model_actions) ||
                                       (screen_ == MenuScreen::delete_model)
                                   ? (store.entries()[model_slot_].present
                                          ? store.entries()[model_slot_].name.data()
                                          : tr::menu_empty)
                                   : store.data().name.data());
        }
        const auto notice = notice_                        ? notice_
                            : screen_ == MenuScreen::editor ? editor_.notice()
                                                            : nullptr;
        if (touch && !notice && !store.busy() && store.editable()) {
            display.small_text_centered(0, menu_detail::footer_split, 58, tr::touch_select_ok);
            display.small_text_centered(menu_detail::footer_split,
                                        coretx::ui::Framebuffer::width - menu_detail::footer_split,
                                        58, tr::touch_back);
        } else {
            display.small_text(
                0, 58,
                notice                            ? notice
                : store.busy() || !store.editable() ? store.message()
                : managed                           ? tr::tank_readonly
                : features::tankmix && (screen_ == MenuScreen::editor) &&
                        (editor_.page() == coretx::ui::Page::tank)
                    ? tr::tank_disable_help
                : screen_ == MenuScreen::rename || screen_ == MenuScreen::rename_output
                    ? tr::menu_name_help
                : editing_ && ((screen_ == MenuScreen::multiswitch_button && selected_ == 0) ||
                               (features::switch_label_text_editor && screen_ == MenuScreen::switch_labels))
                    ? tr::menu_name_help
                : screen_ == MenuScreen::logical_editor ? tr::menu_logical_help
                : (screen_ == MenuScreen::editor) && (editor_.page() == coretx::ui::Page::curves)
                    ? tr::menu_curve_help
                : features::output_names && screen_ == MenuScreen::editor && !details_ &&
                        editor_.page() == coretx::ui::Page::outputs ? tr::output_name_help
                : (screen_ == MenuScreen::editor) && !details_ ? tr::menu_hold_help
                                                               : tr::menu_help);
        }
    }

  private:
    constexpr void render_multiswitch_setup(const Model& model, coretx::ui::Framebuffer& display,
                                            const std::size_t first) const noexcept {
        namespace tr = coretx::ui::tr;
        for (std::size_t i{first}; (i < row_count()) && (i < (first + menu_detail::visible_rows));
             ++i) {
            const int y =
                menu_detail::list_y + static_cast<int>(i - first) * menu_detail::row_height;
            const bool ink = i != selected_;
            menu_detail::row(display, i, selected_, first, "");
            if (screen_ == MenuScreen::multiswitch) {
                if (i == multiswitch_page_count) {
                    display.text(1, y, tr::menu_multiswitch_beep, ink);
                    const std::string_view text =
                        model.multiswitch_beep ? tr::menu_yes : tr::menu_no;
                    display.text(ui::Framebuffer::width - static_cast<int>(text.size()) * 6,
                                 y, text, ink);
                    continue;
                }
                display.text(1, y, "MS", ink);
                display.number(30, y, static_cast<std::int32_t>(i + 1), ink);
                if (const auto address = model.multiswitch[i].address; address < 0) {
                    display.text(ui::Framebuffer::width -
                                     static_cast<int>(std::string_view{tr::radio_off}.size()) * 6,
                                 y, tr::radio_off, ink);
                } else {
                    display.number(ui::Framebuffer::width - 1, y, address, ink);
                }
                continue;
            }
            const auto& page = model.multiswitch[multiswitch_slot_];
            if ((screen_ == MenuScreen::multiswitch_page) && (i == 0)) {
                display.text(1, y, tr::multiswitch_address, ink);
                if (const int address = editing_ && (selected_ == 0) ? draft_value_ : page.address;
                    address < 0) {
                    display.text(ui::Framebuffer::width -
                                     static_cast<int>(std::string_view{tr::radio_off}.size()) * 6,
                                 y, tr::radio_off, ink);
                } else {
                    display.number(ui::Framebuffer::width - 1, y, address, ink);
                }
            } else if ((screen_ == MenuScreen::multiswitch_page) &&
                       (i == multiswitch_function_count + 1)) {
                display.text(1, y, tr::multiswitch_layout, ink);
                const auto layout =
                    editing_ && selected_ == i ? draft_value_ : static_cast<int>(page.layout);
                const std::string_view text = layout == 0 ? "2x4" : layout == 1 ? "2x2" : "1x2";
                display.text(ui::Framebuffer::width - static_cast<int>(text.size()) * 6,
                             y, text, ink);
            } else if (screen_ == MenuScreen::multiswitch_page) {
                const auto& control = page.controls[i - 1];
                const int address = control.target_address(page.address);
                const int digits = address < 0 ? 3 : address >= 100 ? 3 : address >= 10 ? 2 : 1;
                display.number(7, y, control.output() + 1, ink);
                display.text(7, y, "@", ink);
                if (address < 0) {
                    display.text(13, y, tr::radio_off, ink);
                } else {
                    display.number(13 + digits * 6, y, address, ink);
                }
                MultiSwitchLabel buffer{};
                const auto label = multiswitch_label(page.labels[i - 1], buffer, i - 1);
                display.text(38, y, label, ink);
                display.compact();
                menu_detail::condition(display, 84, y + 2, control.condition(), ink);
                display.compact(false);
                display.text(120, y, (page.momentary & (1U << (i - 1))) != 0 ? "T" : "S", ink);
            } else if (i == 0) {
                display.text(1, y, tr::multiswitch_text, ink);
                MultiSwitchLabel label = editing_ && (selected_ == 0)
                                             ? multiswitch_label_
                                             : page.labels[multiswitch_button_];
                for (auto& character : label) {
                    if (character == 0) {
                        character = ' ';
                    }
                }
                display.text(90, y, {label.data(), label.size()}, ink);
                if (editing_ && (selected_ == 0)) {
                    display.rectangle(90 + static_cast<int>(multiswitch_cursor_) * 6, y + 8, 5, 1,
                                      ink);
                }
            } else if (i == 1) {
                display.text(1, y, tr::multiswitch_type, ink);
                const bool momentary = editing_ && (selected_ == 1)
                                           ? draft_value_ != 0
                                           : (page.momentary & (1U << multiswitch_button_)) != 0;
                const std::string_view type =
                    momentary ? tr::multiswitch_momentary : tr::multiswitch_toggle;
                display.compact();
                display.text(ui::Framebuffer::width - 1 - static_cast<int>(type.size()) * 4,
                             y + 2, type, ink);
                display.compact(false);
            } else {
                const auto& control = page.controls[multiswitch_button_];
                const bool editing = editing_ && (selected_ == i);
                display.text(1, y,
                             i == 2   ? tr::multiswitch_output
                             : i == 3 ? tr::multiswitch_address
                                      : tr::multiswitch_source,
                             ink);
                if (i == 2) {
                    display.number(ui::Framebuffer::width - 1, y,
                                   (editing ? draft_value_ : control.output()) + 1, ink);
                } else if (i == 3) {
                    const auto address = editing ? draft_value_ : control.address();
                    if (address < 0) {
                        const std::string_view inherited{tr::multiswitch_inherit};
                        display.text(ui::Framebuffer::width - 1 -
                                         static_cast<int>(inherited.size()) * 6,
                                     y, inherited,
                                     ink);
                    } else {
                        display.number(ui::Framebuffer::width - 1, y, address, ink);
                    }
                } else {
                    const auto condition = editing ? menu_detail::select_condition(draft_value_)
                                                   : control.condition();
                    if (condition.enabled()) {
                        menu_detail::condition(display, 101, y, condition, ink);
                    } else {
                        display.text(109, y, "---", ink);
                    }
                }
            }
        }
        if (screen_ != MenuScreen::multiswitch) {
            display.compact();
            display.text(100, 2, "MS");
            display.number(115, 2, multiswitch_slot_ + 1);
            if (screen_ == MenuScreen::multiswitch_button) {
                display.number(ui::Framebuffer::width - 1, 2, multiswitch_button_ + 1);
            }
            display.compact(false);
        }
    }
    constexpr void move_selection(const Key key, const std::size_t count) noexcept {
        if ((key == Key::up) && (selected_ > 0)) {
            --selected_;
        } else if ((key == Key::down) && ((selected_ + 1) < count)) {
            ++selected_;
        }
    }
    [[nodiscard]] static constexpr std::uint32_t multiswitch_mask(const Model& model) noexcept {
        if constexpr (features::multiswitch) {
            return coretx::multiswitch::available(model);
        }
        return 0;
    }
    constexpr void change_logical(const int direction,
                                  const coretx::ui::detail::SwitchChoices& choices,
                                  const Diagnostics& diagnostics) noexcept {
        auto& line = logical_draft_;
        const auto change = [direction](const int value, const int minimum,
                                        const int maximum) constexpr {
            return std::clamp(value + direction, minimum, maximum);
        };
        if (selected_ == 0) {
            line.function =
                static_cast<LogicalFunction>(change(static_cast<int>(line.function), 0, 10));
            // Changing the function starts with safe physical operands.
            line.a = line.b = 0;
            line.position_a = line.position_b = SwitchPosition::up;
            line.inverted_a = line.inverted_b = false;
        } else if ((selected_ == 1) || (selected_ == 2)) {
            auto& index = selected_ == 1 ? line.a : line.b;
            auto& position = selected_ == 1 ? line.position_a : line.position_b;
            auto& inverted = selected_ == 1 ? line.inverted_a : line.inverted_b;
            if (coretx::detail::boolean_function(line.function)) {
                // Boolean operands are one choice of switch, position and negation, e.g. "!SA^".
                const auto choice = coretx::ui::detail::step_condition(
                    menu_detail::condition_choice({true, index, position, inverted}), direction,
                    choices, condition_count + 1);
                if (choice != 0) {
                    const auto condition = menu_detail::select_condition(choice);
                    index = condition.index();
                    position = condition.position();
                    inverted = condition.inverted();
                }
            } else if (selected_ == 1) {
                // Comparison sources are signed: negative values select the inverted source.
                constexpr int sources = static_cast<int>(analog_count + switch_count);
                const auto resolved = resolve_source(
                    comparison_source(index), diagnostics.analog_mask(), diagnostics.switch_mask());
                const int current = comparison_source_index(resolved) + 1;
                int choice = inverted ? -current : current;
                for (;;) {
                    const auto next = change(choice, -sources, sources);
                    if (next == choice) {
                        return;
                    }
                    choice = next;
                    if (choice == 0) {
                        continue;
                    }
                    const auto source = comparison_source(
                        static_cast<std::size_t>((choice < 0 ? -choice : choice) - 1));
                    if (source.kind == SourceKind::analog
                            ? (diagnostics.analog_mask() & (1U << source.index)) != 0
                            : (diagnostics.switch_mask() & (1U << source.index)) != 0) {
                        break;
                    }
                }
                inverted = choice < 0;
                index = static_cast<std::uint8_t>((choice < 0 ? -choice : choice) - 1);
            }
        } else if (selected_ == 3) {
            const auto current = coretx::ui::detail::to_percent(line.threshold);
            if (const auto next = change(current, -100, 100); next != current) {
                line.threshold = static_cast<std::int16_t>(coretx::ui::detail::from_percent(next));
            }
        } else {
            line.inverted = !line.inverted;
        }
    }
    constexpr void render_logical_field(coretx::ui::Framebuffer& display, const std::size_t field,
                                        const int y, const bool ink,
                                        const Diagnostics& diagnostics) const noexcept {
        const auto& line = logical_draft_;
        if (field == 0) {
            display.text(64, y,
                         menu_detail::logical_functions[static_cast<std::size_t>(line.function)],
                         ink);
        } else if ((field == 1) || (field == 2)) {
            const auto index = field == 1 ? line.a : line.b;
            if (coretx::detail::boolean_function(line.function)) {
                menu_detail::condition(
                    display, 96, y,
                    field == 1 ? Condition{true, index, line.position_a, line.inverted_a}
                               : Condition{true, index, line.position_b, line.inverted_b},
                    ink);
            } else if (field == 1) {
                if (line.inverted_a) {
                    display.text(90, y, "-", ink);
                }
                coretx::ui::detail::draw_source(display, 96, y,
                                                resolve_source(comparison_source(index),
                                                               diagnostics.analog_mask(),
                                                               diagnostics.switch_mask()),
                                                ink, &switch_names);
            } else {
                display.text(111, y, "--", ink);
            }
        } else {
            const int value =
                field == 3 ? coretx::ui::detail::to_percent(line.threshold) : line.inverted;
            display.number(ui::Framebuffer::width - 1, y, value, ink);
        }
    }
    static constexpr void draw_auxiliary_crsf_label(coretx::ui::Framebuffer& display, const int y,
                                                    const std::size_t number,
                                                    const std::string_view suffix, const bool baud,
                                                    const bool ink) noexcept {
        constexpr std::string_view prefix = "CRSF ";
        const auto advance = display.character_width();
        display.text(1, y, prefix, ink);
        int x = 1 + (static_cast<int>(prefix.size()) + (number < 10 ? 1 : number < 100 ? 2 : 3)) *
                        advance;
        display.unsigned_number(x, y, static_cast<std::uint32_t>(number), ink);
        if (!suffix.empty()) {
            x += advance;
            display.text(x, y, suffix, ink);
            x += static_cast<int>(suffix.size()) * advance;
        }
        if (baud) {
            display.text(x, y, " Baud", ink);
        }
    }

    [[nodiscard]] constexpr std::size_t row_count(const bool show_rf_bind = false) const noexcept {
        return screen_ == MenuScreen::root ? 3
               : screen_ == MenuScreen::radio
                   ? backlight_row + 1 + 3 * features::x9e
               : screen_ == MenuScreen::models ? models::count
               : screen_ == MenuScreen::setup
                   ? review_row + 1 + features::x9e + rx_voltage_menu
               : channel_block_menu && screen_ == MenuScreen::crsf_channel_blocks ? channel_block_links
               : screen_ == MenuScreen::rx_voltage ? voltage_links * 2
               : screen_ == MenuScreen::curves ? curve_count
               : screen_ == MenuScreen::trims  ? input_profile.trim_buttons ? (trim_count * 2) : trim_count
               : screen_ == MenuScreen::multiswitch        ? multiswitch_page_count + 1
               : screen_ == MenuScreen::multiswitch_page   ? multiswitch_function_count + 2
               : screen_ == MenuScreen::multiswitch_button ? 5
               : screen_ == MenuScreen::dashboard_channels ? Model{}.dashboard_channels.size()
               : screen_ == MenuScreen::logical_switches   ? logical_switch_count
               : screen_ == MenuScreen::logical_editor ? menu_detail::logical_fields.size()
               : screen_ == MenuScreen::rf
                   ? menu_detail::arming_mode_row(show_rf_bind) + 2U * features::crsf
               : screen_ == MenuScreen::model_actions ? (can_initialize_ ? 6U : 5U)
                                                      : 2;
    }
    [[nodiscard]] constexpr const char* title() const noexcept {
        namespace tr = coretx::ui::tr;
        if (channel_block_menu && screen_ == MenuScreen::crsf_channel_blocks) {
            return tr::menu_crsf_channel_blocks;
        }
        if (features::switch_labels && screen_ == MenuScreen::switch_labels) {
            return tr::menu_switch_labels;
        }
        switch (screen_) {
        case MenuScreen::root:
            return tr::menu_title;
        case MenuScreen::models:
            return tr::menu_models;
        case MenuScreen::setup:
            return tr::menu_model_setup;
        case MenuScreen::radio:
            return tr::menu_radio_setup;
        case MenuScreen::rf:
            return tr::menu_radio_config;
        case MenuScreen::model_actions:
            return tr::menu_models;
        case MenuScreen::rename_output:
            return tr::output_name;
        case MenuScreen::rename:
            return tr::menu_rename;
        case MenuScreen::delete_model:
            return tr::menu_delete;
        case MenuScreen::initialize_models:
            return tr::menu_initialize_title;
        case MenuScreen::model_review:
            return tr::model_review;
        case MenuScreen::reset_top_hf:
            return tr::menu_top_hf_reset;
        case MenuScreen::reset_top_operation:
            return tr::menu_top_operation_reset;
        case MenuScreen::rx_voltage:
            return tr::menu_rx_voltage;
        case MenuScreen::editor:
            return editor_.page() == coretx::ui::Page::inputs   ? tr::menu_inputs
                   : editor_.page() == coretx::ui::Page::mixes  ? tr::menu_mixers
                   : editor_.page() == coretx::ui::Page::curves ? tr::menu_curves
                   : features::tankmix && (editor_.page() == coretx::ui::Page::tank)
                       ? tr::menu_tank
                       : tr::menu_outputs;
        case MenuScreen::curves:
            return tr::menu_curves;
        case MenuScreen::dashboard_channels:
            return tr::menu_dashboard;
        case MenuScreen::logical_switches:
        case MenuScreen::logical_editor:
            return tr::menu_logical;
        case MenuScreen::multiswitch:
        case MenuScreen::multiswitch_page:
        case MenuScreen::multiswitch_button:
            return tr::menu_multiswitch;
        case MenuScreen::trims:
            return tr::menu_trims;
        default:
            return tr::menu_title;
        }
    }
    constexpr void render_editor(const Model& model, const Diagnostics& diagnostics,
                                 coretx::ui::Framebuffer& display) const noexcept {
        namespace tr = coretx::ui::tr;
        using menu_detail::row;
        const auto& frame = diagnostics.evaluation().frame;
        const auto analogs = diagnostics.analog_mask();
        const auto switches = diagnostics.switch_mask();
        const auto page = editor_.page();
        if (features::tankmix && (page == coretx::ui::Page::tank)) {
            const auto selected = editor_.selected_row(model);
            const auto first = selected >= menu_detail::visible_rows
                                   ? selected - menu_detail::visible_rows + 1
                                   : 0;
            for (std::size_t i{first};
                 (i < menu_detail::tank_fields.size()) && (i < first + menu_detail::visible_rows);
                 ++i) {
                const int y =
                    menu_detail::list_y + static_cast<int>(i - first) * menu_detail::row_height;
                const bool ink = i != selected;
                row(display, i, selected, first, menu_detail::tank_fields[i]);
                const int value = i == selected ? editor_.field_value(model)
                                                : coretx::ui::detail::tank_value(model.tank, i);
                if ((i == 0) || (i == 7) || (i == 8)) {
                    display.text(104, y, value ? tr::menu_yes : tr::menu_no, ink);
                } else if ((i <= 4) || (i == 9)) {
                    coretx::ui::detail::indexed_label(display, 104, y, i <= 2 ? "I" : "CH",
                                                      static_cast<std::size_t>(value), ink);
                } else if (i == 10) {
                    if (value != 0) {
                        coretx::ui::detail::indexed_label(display, 104, y, "C",
                                                          static_cast<std::size_t>(value - 1), ink);
                    } else {
                        display.text(104, y, "---", ink);
                    }
                } else {
                    display.number(ui::Framebuffer::width - 1, y, value, ink);
                }
                if (editor_.editing() && (i == selected)) {
                    display.small_text(96, y + 2, "*", ink);
                }
            }
            return;
        }
        if (page == coretx::ui::Page::curves) {
            editor_.render_curve(model, display, menu_detail::list_y, 40);
            return;
        }
        if (editor_.dialog() != coretx::ui::Dialog::none) {
            if (editor_.dialog() == coretx::ui::Dialog::actions) {
                const auto selected = static_cast<std::size_t>(editor_.action());
                const auto first = selected >= menu_detail::visible_rows
                                       ? selected - menu_detail::visible_rows + 1
                                       : 0;
                for (std::size_t i{first};
                     (i < menu_detail::actions.size()) && (i < (first + menu_detail::visible_rows));
                     ++i) {
                    row(display, i, selected, first, menu_detail::actions[i]);
                }
            } else {
                row(display, 0, editor_.confirm_delete() ? 1 : 0, 0, tr::menu_no);
                row(display, 1, editor_.confirm_delete() ? 1 : 0, 0, tr::menu_yes);
            }
            if (editor_.notice()) {
                display.small_text(64, 52, editor_.notice());
            }
            return;
        }
        const auto selected = details_ ? editor_.selected_field() : editor_.selected_row(model);
        const auto selected_position =
            details_ ? coretx::ui::detail::field_position(page, selected) : selected;
        const auto count = details_
                               ? static_cast<std::size_t>(coretx::ui::detail::field_count(page))
                           : page == coretx::ui::Page::inputs ? model.inputs.size()
                           : page == coretx::ui::Page::mixes  ? model.mixes.size()
                                                              : channel_count;
        if (count == 0) {
            display.text(0, 16, tr::menu_empty);
            return;
        }
        const auto first = selected_position >= menu_detail::visible_rows
                               ? selected_position - menu_detail::visible_rows + 1
                               : 0;
        for (std::size_t i{first}; (i < count) && (i < (first + menu_detail::visible_rows)); ++i) {
            const int y =
                menu_detail::list_y + static_cast<int>(i - first) * menu_detail::row_height;
            const bool ink = i != selected_position;
            if (details_) {
                const auto field = coretx::ui::detail::ordered_field(page, i);
                const auto label = page == coretx::ui::Page::inputs
                                       ? menu_detail::input_fields[field]
                                   : page == coretx::ui::Page::mixes
                                       ? menu_detail::mix_fields[field]
                                       : menu_detail::output_fields[field];
                row(display, i, selected_position, first, label);
                const int value = editor_.field_value(model, field);
                if ((page == coretx::ui::Page::outputs) && (field < 3)) {
                    menu_detail::percent(display, ui::Framebuffer::width - 1, y, value, ink);
                } else if ((field == 0) && (page != coretx::ui::Page::outputs)) {
                    const auto source = page == coretx::ui::Page::inputs
                                            ? model.inputs[editor_.selected_row(model)].source
                                            : model.mixes[editor_.selected_row(model)].source;
                    coretx::ui::detail::draw_source(display, 98, y,
                                                    resolve_source(source, analogs, switches), ink,
                                                    &switch_names);
                } else if ((page == coretx::ui::Page::mixes) && (field == 3)) {
                    display.text(116, y, value == 0 ? "+=" : value == 1 ? "*=" : ":=", ink);
                } else if ((page == coretx::ui::Page::inputs) && (field == 4)) {
                    if (value < 2) {
                        display.text(104, y, value == 0 ? "AUTO" : tr::radio_off, ink);
                    } else {
                        coretx::ui::detail::draw_source(
                            display, 104, y,
                            {SourceKind::analog, static_cast<std::uint8_t>(value - 2)}, ink,
                            &switch_names);
                    }
                } else if ((page == coretx::ui::Page::inputs) && (field == 5)) {
                    display.text(110, y, value == 0 ? "+/-" : value == 1 ? "-" : "+", ink);
                } else if (((page == coretx::ui::Page::outputs) && (field == 3)) ||
                           ((page == coretx::ui::Page::inputs) && (field == 6)) ||
                           ((page == coretx::ui::Page::mixes) &&
                            ((field == 4) || (field == 5)))) {
                    const std::string_view answer = value == 0 ? tr::menu_no : tr::menu_yes;
                    display.text(ui::Framebuffer::width - static_cast<int>(answer.size()) * 6,
                                 y, answer, ink);
                } else if ((field ==
                            static_cast<std::size_t>(page == coretx::ui::Page::inputs ? 7 : 6)) &&
                           (page != coretx::ui::Page::outputs)) {
                    coretx::ui::detail::indexed_label(display, 104, y,
                                                      page == coretx::ui::Page::inputs ? "I" : "CH",
                                                      static_cast<std::size_t>(value), ink);
                } else if ((field ==
                          static_cast<std::size_t>(page == coretx::ui::Page::inputs ? 8 : 7)) &&
                         (page != coretx::ui::Page::outputs)) {
                    if (value == 0) {
                        display.text(110, y, tr::radio_off, ink);
                    } else {
                        menu_detail::condition(display, 98, y, menu_detail::select_condition(value),
                                               ink);
                    }
                } else if (((page == coretx::ui::Page::inputs) &&
                            (field == coretx::ui::detail::input_curve_field)) ||
                           ((page == coretx::ui::Page::mixes) &&
                            (field == coretx::ui::detail::mix_curve_field))) {
                    if (value == 0) {
                        display.text(110, y, tr::radio_off, ink);
                    } else {
                        coretx::ui::detail::indexed_label(display, 110, y, "C",
                                                          static_cast<std::size_t>(value - 1), ink);
                    }
                } else {
                    display.number(ui::Framebuffer::width - 1, y, value, ink);
                }
                if (editor_.editing() && (field == selected)) {
                    display.small_text(88, y + 2, "*", ink);
                }
            } else {
                row(display, i, selected, first, "");
                if (page == coretx::ui::Page::outputs) {
                    coretx::ui::detail::indexed_label(display, 0, y, "CH", i, ink);
                    const auto& out = model.outputs[i];
                    const auto name = features::output_names ? output_name_text(model.output_names[i])
                                                              : std::string_view{};
                    if (!name.empty() && !features::x9e) {
                        display.small_text(26, y + 2, name, ink);
                        menu_detail::percent(display, 84, y, out.minimum_permille.value(), ink);
                    } else {
                        menu_detail::percent(display, 72, y, out.minimum_permille.value(), ink);
                    }
                    menu_detail::percent(display, 114, y, out.maximum_permille.value(), ink);
                    display.text(116, y, out.reversed ? "<-" : "->", ink);
                    if constexpr (features::x9e) {
                        display.text(140, y, name, ink);
                    }
                } else {
                    const bool active = page == coretx::ui::Page::inputs
                                            ? frame.active_input_lines[i]
                                            : frame.active_mix_lines[i];
                    coretx::ui::detail::activity_marker(display, y, active, ink);
                    const auto draw = [&](const auto& line) constexpr {
                        coretx::ui::detail::indexed_label(
                            display, 6, y, page == coretx::ui::Page::inputs ? "I" : "CH",
                            line.destination, ink);
                        coretx::ui::detail::draw_source(
                            display, 30, y, resolve_source(line.source, analogs, switches), ink,
                            &switch_names);
                        display.number(92, y, line.weight_percent.value(), ink);
                        display.compact();
                        menu_detail::condition(display, 108, y + 2, line.condition, ink);
                        display.compact(false);
                    };
                    if (page == coretx::ui::Page::inputs) {
                        draw(model.inputs[i]);
                    } else {
                        const auto& line = model.mixes[i];
                        if (features::tankmix && (line.role != MixRole::manual)) {
                            coretx::ui::detail::indexed_label(display, 6, y, "CH", line.destination,
                                                              ink);
                            display.small_text(30, y + 2, menu_detail::tank_label(line.role), ink);
                            display.small_text(104, y + 2, active ? "ON" : "OFF", ink);
                        } else {
                            draw(line);
                            display.text(96, y,
                                         model.mixes[i].multiplex == Multiplex::add        ? "+="
                                         : model.mixes[i].multiplex == Multiplex::multiply ? "*="
                                                                                           : ":=",
                                         ink);
                        }
                    }
                }
            }
        }
    }
    coretx::ui::ModelEditor editor_{};
    models::Name name_{};
    LogicalSwitch logical_draft_{};
    LogicalSwitch logical_saved_field_{};
    MultiSwitchLabel multiswitch_label_{};
    MultiSwitchControl multiswitch_control_{};
    std::uint8_t multiswitch_slot_{}, multiswitch_button_{}, multiswitch_cursor_{};
    const char* notice_{};
    std::size_t selected_{}, model_slot_{}, logical_slot_{};
    int draft_value_{};
    [[no_unique_address]]
    std::conditional_t<features::x9e && (sizeof(CrsfModules) > 0),
                       x9e::BatterySetup, DisabledFeature> top_battery_{};
    MenuScreen screen_{};
    bool details_{}, editing_{};
    bool can_initialize_{};
};

class MinimalMenu {
  public:
    [[nodiscard]] constexpr bool visible() const noexcept { return screen_ != MenuScreen::dashboard; }
    [[nodiscard]] constexpr MenuScreen screen() const noexcept { return screen_; }
    [[nodiscard]] constexpr bool pending_model_edit() const noexcept { return editing_; }
    [[nodiscard]] constexpr bool editing() const noexcept { return editing_; }

    constexpr void open() noexcept {
        screen_ = MenuScreen::root;
        selected_ = 0;
        editing_ = false;
        notice_ = nullptr;
    }
    constexpr void offer_input_recovery(const bool available) noexcept {
        recover_inputs_ = available;
    }
    constexpr void model_changed(const std::size_t index) noexcept {
        if (screen_ == MenuScreen::models) {
            selected_ = index;
        }
    }

    template <typename Store>
    constexpr MenuCommand handle(const Key key, Store& store, Diagnostics& diagnostics,
                                 const RadioOutput output, bool review_required = false) noexcept {
        namespace tr = coretx::ui::tr;
        const RootRows rows{store.data(), review_required};
        if (key == Key::cancel_long || (key == Key::cancel && screen_ == MenuScreen::root)) {
            screen_ = MenuScreen::dashboard;
            editing_ = false;
        } else if (screen_ == MenuScreen::rf) {
            if (key == Key::cancel) {
                if (editing_) {
                    editing_ = false;
                } else {
                    open();
                    selected_ = rows.arming;
                }
            } else if (output != RadioOutput::off) {
                editing_ = false;
                notice_ = tr::menu_rf_off;
            } else if (!store.editable() || store.busy()) {
                notice_ = store.message();
            } else if (!editing_) {
                if (key == Key::up) selected_ = 0;
                else if (key == Key::down) selected_ = 1;
                else if (key == Key::ok) {
                    draft_value_ = selected_ == 0 ? store.data().model.elrs_arming.switch_mode
                        : menu_detail::condition_choice(store.data().model.elrs_arming.condition);
                    editing_ = true;
                }
            } else if (key == Key::up || key == Key::down) {
                draft_value_ = selected_ == 0 ? 1 - draft_value_
                    : menu_detail::change_condition(draft_value_, key == Key::up ? 1 : -1,
                                                    diagnostics, true);
            } else if (key == Key::ok) {
                auto& arming = store.data().model.elrs_arming;
                const auto old = arming;
                if (selected_ == 0) arming.switch_mode = draft_value_ != 0;
                else arming.condition = menu_detail::select_condition(draft_value_);
                if (!store.save()) {
                    arming = old;
                    notice_ = store.message();
                } else {
                    editing_ = false;
                    notice_ = arming.switch_mode && !arming.condition.enabled()
                        ? tr::elrs_arm_switch_missing : nullptr;
                }
            }
        } else if (key == Key::cancel && screen_ == MenuScreen::models) {
            open();
        } else if (visible()) {
            const bool listing = screen_ == MenuScreen::models;
            const std::size_t count = listing ? models::count : rows.input_recovery + recover_inputs_;
            selected_ = std::min(selected_, count - 1);
            if (key == Key::up && selected_ > 0) {
                --selected_;
                notice_ = nullptr;
            } else if (key == Key::down && selected_ + 1 < count) {
                ++selected_;
                notice_ = nullptr;
            } else if (key == Key::ok) {
                if (serial_rf && !listing && selected_ == rows.rf) {
                    return MenuCommand::output;
                } else if (rows.show_bind && !listing && selected_ == rows.bind) {
                    return MenuCommand::bind;
                } else if (rows.show_crsf && !listing && selected_ == rows.crsf) {
                    return MenuCommand::crsf_config;
                } else if (rows.show_crsf && !listing && selected_ == rows.arming &&
                           output == RadioOutput::off && store.editable() && !store.busy()) {
                    screen_ = MenuScreen::rf;
                    selected_ = 0;
                    notice_ = nullptr;
                } else if (output != RadioOutput::off) {
                    notice_ = tr::menu_rf_off;
                } else if (store.busy()) {
                    notice_ = store.message();
                } else if (receiver_output_editor && !listing && selected_ == rows.receiver_output) {
                    if (store.editable()) return MenuCommand::receiver_output;
                    notice_ = store.message();
                } else if (listing) {
                    if (!store.catalog_loaded() || !store.select(selected_)) {
                        notice_ = store.message();
                    } else {
                        notice_ = nullptr;
                    }
                } else if (selected_ == 0) {
                    screen_ = MenuScreen::models;
                    selected_ = store.active();
                    notice_ = nullptr;
                } else if (features::i6_uart_transfer && selected_ == 1) {
                    return MenuCommand::serial_model_transfer;
                } else if (rows.show_review && selected_ == review_row) {
                    return MenuCommand::model_review;
                } else if (recover_inputs_) {
                    return MenuCommand::input_setup;
                }
            }
        }
        return {};
    }

    template <typename Store>
    constexpr void render(const Store& store, const Diagnostics&, const RadioOutput output,
                          coretx::ui::Framebuffer& display, bool binding,
                          bool review_required) const noexcept {
        namespace tr = coretx::ui::tr;
        using namespace menu_detail;
        display.clear();
        display.compact(false);
        if (screen_ == MenuScreen::rf) {
            display.text(0, 0, tr::menu_elrs_arm_mode);
            const auto& arming = store.data().model.elrs_arming;
            for (std::size_t i{}; i < 2; ++i) {
                row(display, i, selected_, 0,
                    i == 0 ? tr::menu_elrs_arm_mode : tr::menu_elrs_arm_switch);
                const int y = list_y + static_cast<int>(i) * row_height;
                const bool ink = i != selected_;
                const auto value = editing_ && selected_ == i ? draft_value_
                    : i == 0 ? static_cast<int>(arming.switch_mode)
                             : condition_choice(arming.condition);
                if (i == 0) {
                    const std::string_view text = value ? tr::elrs_arm_switch : "CH5";
                    display.text(ui::Framebuffer::width - static_cast<int>(text.size()) * 6,
                                 y, text, ink);
                } else if (value == 0) {
                    display.text(ui::Framebuffer::width - (arming.switch_mode ? 18 : 12), y,
                                 arming.switch_mode ? "--!" : "--", ink);
                } else {
                    condition(display, 98, y, select_condition(value), ink);
                }
            }
        } else if (screen_ == MenuScreen::models) {
            display.text(0, 0, tr::menu_models);
            if (store.catalog_loaded()) {
                const auto first = selected_ >= visible_rows ? selected_ - visible_rows + 1 : 0;
                model_rows(store, display, selected_, first);
            }
        } else {
            const RootRows rows{store.data(), review_required};
            display.text(0, 0, tr::menu_title);
            const auto selected = std::min(selected_, rows.input_recovery + recover_inputs_ - 1);
            const auto first = selected >= visible_rows ? selected - visible_rows + 1 : 0;
            row(display, 0, selected, first, tr::menu_models);
            if constexpr (features::i6_uart_transfer) {
                row(display, 1, selected, first, tr::uart_model_transfer);
            }
            if (rows.show_review) {
                row(display, review_row, selected, first, tr::model_review_question);
            }
            if constexpr (serial_rf) {
                row(display, rows.rf, selected, first,
                    output == RadioOutput::off ? tr::uart_rf_on : tr::uart_rf_off);
            }
            if (rows.show_bind) {
                row(display, rows.bind, selected, first, binding ? tr::radio_binding : tr::menu_bind);
            }
            if (rows.show_crsf) {
                row(display, rows.crsf, selected, first, tr::menu_crsf_config);
            }
            if constexpr (receiver_output_editor) {
                row(display, rows.receiver_output, selected, first,
                    store.data().radio.receiver_output == afhds2a::ReceiverOutput::sbus
                        ? "RX: S.BUS" : "RX: i-BUS");
            }
            if (rows.show_crsf) {
                row(display, rows.arming, selected, first, tr::menu_elrs_arm_mode);
            }
            if (recover_inputs_) {
                row(display, rows.input_recovery, selected, first, tr::inputs_reset);
            }
        }
        display.small_text(0, 58, notice_ ? notice_
                                  : store.busy() || !store.editable() ||
                                            (screen_ == MenuScreen::models && !store.catalog_loaded())
                                      ? store.message()
                                      : tr::menu_help);
    }

  private:
    static constexpr bool serial_afhds = features::i6_uart_transfer && features::a7105;
    static constexpr bool receiver_output_editor = serial_afhds && features::web_input_help;
    static constexpr bool serial_rf = features::i6_uart_transfer && (features::crsf || serial_afhds);
    static constexpr bool serial_crsf = features::i6_uart_transfer && features::crsf;
    static constexpr std::size_t review_row = 2;
    struct RootRows {
        constexpr RootRows(const models::Data& model, bool review_required) noexcept
            : show_review{serial_rf && review_required},
              show_bind{serial_afhds && menu_detail::bind_available(model.radio.output)},
              show_crsf{serial_crsf && model.radio.output == RadioOutput::external},
              rf{(features::i6_uart_transfer ? 2U : 1U) + show_review},
              bind{rf + serial_rf}, crsf{bind + show_bind},
              receiver_output{crsf + show_crsf}, arming{receiver_output + receiver_output_editor},
              input_recovery{arming + show_crsf} {}

        bool show_review, show_bind, show_crsf;
        std::size_t rf, bind, crsf, receiver_output, arming, input_recovery;
    };
    MenuScreen screen_{};
    std::size_t selected_{};
    const char* notice_{};
    bool recover_inputs_{};
    bool editing_{};
    int draft_value_{};
};

} // namespace coretx::firmware
