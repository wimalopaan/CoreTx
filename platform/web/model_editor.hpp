// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/menu.hpp"
#include "boards/common/model_codec.hpp"
#include "boards/common/switch_labels.hpp"
#include "coretx/radio/multiswitch.hpp"
#include "coretx/ui/detail/input_help_impl.hpp"
#include "platform/web/model_template.hpp"

#include <cmath>
#include <optional>
#include <string>

namespace coretx::web {

namespace editor_detail {
inline void quote(std::string& out, const std::string_view text) {
    constexpr char hex[] = "0123456789abcdef";
    out += '"';
    for (const char raw : text) {
        const auto ch = static_cast<unsigned char>(raw);
        if (ch == '"' || ch == '\\') {
            out += '\\';
            out += static_cast<char>(ch);
        } else if (ch < 32) {
            out += "\\u00";
            out += hex[ch >> 4];
            out += hex[ch & 15];
        } else {
            out += static_cast<char>(ch);
        }
    }
    out += '"';
}

inline const char* validation_message(const Status& status) {
    switch (status.code) {
    case ErrorCode::none:
        return "";
    case ErrorCode::logical_cycle:
        return translate("Zyklus in den virtuellen Schaltern.", "Cycle in virtual switches.");
    case ErrorCode::logical_settings:
        return translate("Ungueltige Operanden eines virtuellen Schalters.",
                         "Invalid virtual switch operands.");
    case ErrorCode::condition:
        return translate("Ungueltige Schaltbedingung.", "Invalid switch condition.");
    case ErrorCode::source:
        return translate("Ungueltige Quelle.", "Invalid source.");
    case ErrorCode::output_settings:
        return translate("Minimum darf Maximum nicht ueberschreiten.",
                         "Minimum must not exceed maximum.");
    case ErrorCode::input_settings:
        return translate("Ungueltige Eingangseinstellungen.", "Invalid input settings.");
    case ErrorCode::mix_settings:
        return translate("Ungueltige Mischereinstellungen.", "Invalid mixer settings.");
    case ErrorCode::line_order:
        return translate("Zeilen muessen nach ihrem Ziel gruppiert bleiben.",
                         "Lines must remain grouped by destination.");
    case ErrorCode::destination:
        return translate("Ungueltiges Ziel.", "Invalid destination.");
    case ErrorCode::curve_settings:
        return translate("Ungueltige Kurvenpunkte.", "Invalid curve points.");
    case ErrorCode::tank_settings:
        return translate("Ungueltige Kettenmischer-Einstellungen.", "Invalid tank mixer settings.");
    case ErrorCode::tank_conflict:
        return translate("Kettenmischer-Kanal durch manuellen Mischer belegt.",
                         "Tank mixer channel is occupied by a manual mixer.");
    case ErrorCode::tank_unavailable:
        return translate("Kettenmischer-Modul ist nicht verfuegbar.",
                         "Tank mixer module is unavailable.");
    case ErrorCode::capacity:
        return translate("Zu viele Mischerzeilen einschliesslich Modulzeilen.",
                         "Too many mixer lines including module lines.");
    case ErrorCode::multiswitch_settings:
        return translate("Ungueltige MultiSwitch-Einstellungen.", "Invalid MultiSwitch settings.");
    case ErrorCode::multiswitch_duplicate:
        return translate("MultiSwitch-Ausgang ist mehrfach belegt.",
                         "MultiSwitch output is assigned more than once.");
    default:
        return localize_error(error_message(status.code));
    }
}

inline int error_section(const Status& status) {
    if (status.code == ErrorCode::logical_cycle || status.code == ErrorCode::logical_settings) {
        return 3;
    }
    return status.stage == Stage::inputs    ? 0
           : status.stage == Stage::mixes   ? 1
           : status.stage == Stage::outputs ? 2
                                            : -1;
}
inline ui::detail::SwitchChoices model_switch_choices(const firmware::Diagnostics& diagnostics,
                                                      const Model& model) {
    auto choices = firmware::menu_detail::switch_choices(
        diagnostics, firmware::features::multiswitch ? multiswitch::available(model) : 0);
    if constexpr (firmware::input_profile.trim_buttons) {
        choices.switches = (choices.switches & ((1U << physical_switch_count) - 1U)) |
                           (std::uint32_t{model.trim_switches} << physical_switch_count);
    }
    choices.logical = 0;
    for (std::size_t i{0}; i < logical_switch_count; ++i) {
        if (model.logical_switches[i].function != LogicalFunction::disabled) {
            choices.logical |= logical_bit(i);
        }
    }
    return choices;
}

inline constexpr auto multiswitch_condition_count = switch_count + legacy_logical_switch_count;

inline ui::detail::SwitchChoices multiswitch_choices(const firmware::Diagnostics& diagnostics,
                                                     const Model& model) {
    auto choices = model_switch_choices(diagnostics, model);
    choices.multiswitch = 0;
    return choices;
}
} // namespace editor_detail

class ModelEditor {
    using Record = firmware::models::Record;

  public:
    [[nodiscard]] bool active() const noexcept { return active_; }
    void reset() {
        active_ = false;
        live_source_.reset();
        error_.clear();
        observed_ = {};
        advance_token();
    }

    template <typename App> int begin_live(const App& app, const Record& record) {
        namespace models = firmware::models;
        models::Data data{};
        models::Info info{};
        coretx::storage::detail::Reader header{record};
        header.position = 12;
        std::uint32_t transmitter{};
        header.word(transmitter);
        if (record[5] >= models::count ||
            models::decode(record, record[5], afhds2a::TxId{transmitter}, data, info) != 1 ||
            !info.present) {
            return fail(translate("Sendermodell ungueltig.", "Invalid transmitter model."));
        }
        if (begin(app) != 0) {
            return -1;
        }
        live_source_ = data;
        live_slot_ = record[5];
        draft_ = data.model;
        changed();
        service(app);
        return 0;
    }

    template <typename App>
    int export_live(const App& app, const std::uint32_t token, Record& record) {
        if (!live_source_ || !editable(app, token) || !status_) {
            return -1;
        }
        auto data = *live_source_;
        data.model = draft_;
        return firmware::models::encode(data, live_slot_, true, 0, record) ? 0 : -1;
    }

    template <typename App>
    int set_live_radio(const App& app, const std::uint32_t token, const int output, const int mode,
                       const int receiver_output) {
        if (!live_source_ || !editable(app, token)) {
            return -1;
        }
        if (output < 0 || output > static_cast<int>(firmware::RadioOutput::external) ||
            mode < 0 || mode > static_cast<int>(afhds2a::ChannelMode::extended16) ||
            receiver_output < 0 || receiver_output > static_cast<int>(afhds2a::ReceiverOutput::sbus)) {
            return fail(translate("Ungueltige HF-Einstellung.", "Invalid RF setting."));
        }
        auto& radio = live_source_->radio;
        radio.output = static_cast<firmware::RadioOutput>(output);
        radio.channel_mode = static_cast<afhds2a::ChannelMode>(mode);
        radio.receiver_output = static_cast<afhds2a::ReceiverOutput>(receiver_output);
        changed();
        service(app);
        return 0;
    }

    template <typename App>
    int set_multiswitch_target(const App& app, const std::uint32_t token, const int page_index,
                               const int button_index, const int address, const int output,
                               const int momentary) {
        error_.clear();
        if (!editable(app, token)) {
            return -1;
        }
        auto* page = multiswitch_page(page_index);
        if (!page || button_index < -1 || address < -1 || address > 255) {
            return invalid_multiswitch();
        }
        if (button_index == -1) {
            page->address = static_cast<std::int16_t>(address);
        } else {
            const auto button = static_cast<std::size_t>(button_index);
            if (button >= multiswitch_buttons(page->layout) || output < 1 ||
                output > static_cast<int>(multiswitch_function_count) ||
                momentary < 0 || momentary > 1) {
                return invalid_multiswitch();
            }
            auto& control = page->controls[button];
            (void)control.set_address(address);
            (void)control.set_output(static_cast<std::uint8_t>(output - 1));
            const auto mask = 1U << button;
            page->momentary = static_cast<std::uint8_t>((page->momentary & ~mask) |
                                                        (momentary ? mask : 0U));
        }
        changed();
        service(app);
        return 0;
    }

    template <typename App>
    int set_multiswitch_detail(const App& app, const std::uint32_t token, const int page_index,
                               const int button_index, const int value,
                               const std::optional<std::string_view> label) {
        error_.clear();
        if (!editable(app, token)) return -1;
        auto* page = multiswitch_page(page_index);
        if (live_source_ || !page) return invalid_multiswitch();
        if (button_index == -1 && !label) {
            if (value < 0 || value > std::to_underlying(MultiSwitchLayout::rows1_columns2)) {
                return invalid_multiswitch();
            }
            page->layout = static_cast<MultiSwitchLayout>(value);
        } else {
            const auto button = static_cast<std::size_t>(button_index);
            if (button >= multiswitch_buttons(page->layout)) return invalid_multiswitch();
            if (label) {
                if (label->size() > multiswitch_label_length ||
                    !std::ranges::all_of(*label, [](char ch) { return ch >= ' ' && ch <= '~'; })) {
                    return fail(translate("MultiSwitch-Beschriftung: Bis zu sechs druckbare ASCII-Zeichen erlaubt.",
                                          "MultiSwitch label: At most six printable ASCII characters allowed."));
                }
                page->labels[button] = {};
                std::ranges::copy(*label, page->labels[button].begin());
            } else {
                constexpr auto limit = static_cast<int>(editor_detail::multiswitch_condition_count) *
                                       ui::detail::condition_positions;
                if (value < -limit || value > limit) return invalid_multiswitch();
                const auto condition = ui::detail::select_condition(value);
                if ((condition.enabled() && !ui::detail::condition_available(
                                                condition, editor_detail::multiswitch_choices(
                                                               app.diagnostics(), draft_))) ||
                    !page->controls[button].set_condition(condition)) {
                    return invalid_multiswitch();
                }
            }
        }
        changed();
        service(app);
        return 0;
    }

    template <typename App> int begin(const App& app) {
        error_.clear();
        if (active_) {
            return fail(translate("Es ist bereits ein Modell-Entwurf offen.",
                                  "A model draft is already open."));
        }
        if (!app.model_editor_ready() || !capture(app, baseline_)) {
            return fail(translate(
                "HF ausschalten und offene LCD-Eingaben oder Speichervorgaenge abschliessen.",
                "Turn RF off and finish pending LCD edits or storage operations."));
        }
        draft_ = app.models().data().model;
        input_setup_ = app.diagnostics().input_setup();
        active_ = true;
        changed();
        service(app);
        return 0;
    }

    template <typename App>
    int confirm_review(App& app, const std::uint32_t token, const std::uint32_t stamp) {
        error_.clear();
        common(app);
        if (active_ || token != token_ || stamp != stamp_) {
            return fail(translate("Modell oder Geberkonfiguration wurde geaendert.",
                                  "The model or input configuration changed."));
        }
        if (const auto error = app.confirm_model_review()) {
            return fail(localize_error(error));
        }
        advance_token();
        return 0;
    }

    int discard(const std::uint32_t token) {
        error_.clear();
        if (!active_ || token != token_) {
            return fail(
                translate("Der Modell-Entwurf wurde gewechselt.", "The model draft changed."));
        }
        active_ = false;
        live_source_.reset();
        advance_token();
        return 0;
    }

    template <typename App>
    int set_switch_label(App& app, const std::uint32_t token, const std::uint32_t stamp,
                         const int index, const std::string_view text) {
        error_.clear();
        if constexpr (firmware::features::switch_labels) {
            if (!live_source_) {
                if (!active_) {
                    common(app);
                    if (token != token_ || stamp != stamp_) {
                        return fail(translate("Modell oder Geberkonfiguration wurde geaendert.",
                                              "The model or input configuration changed."));
                    }
                    if (!app.live_switch_label_ready() || index < 0) {
                        return fail(ui::tr::bad_request);
                    }
                } else if (!editable(app, token)) {
                    return -1;
                }
                std::remove_cvref_t<decltype(app.models().data().model)>& draft = draft_;
                auto& draft_settings = draft.switch_label_settings();
                if (index == -1 && (text == "0" || text == "1")) {
                    draft_settings.enabled = text == "1";
                } else if (index >= 0 &&
                           (!active_ || firmware::SwitchLabelUsage{draft_, app.diagnostics()}.editable(
                                            static_cast<std::size_t>(index))) &&
                           text.size() <= multiswitch_label_length &&
                           text.find_first_not_of(firmware::menu_detail::label_characters) ==
                               text.npos) {
                    MultiSwitchLabel label{};
                    if (text.find_first_not_of(' ') != text.npos) {
                        std::ranges::copy(text, label.begin());
                    }
                    if (!active_) {
                        if (const auto error = app.save_live_switch_label(static_cast<std::size_t>(index), label)) {
                            return fail(error);
                        }
                        return 0;
                    }
                    draft_settings.position_text[static_cast<std::size_t>(index)] = label;
                } else {
                    return fail(translate("Schalterposition nicht editierbar oder ungueltiger Schaltertext.",
                                          "Switch position is not editable or the label is invalid."));
                }
                changed();
                service(app);
                return 0;
            }
        }
        return fail(translate("Schaltertexte werden nicht unterstuetzt.",
                              "Switch labels are not supported."));
    }

    template <typename App>
    int set(const App& app, const std::uint32_t token, const int section, const int row,
            const int column, const double value) {
        error_.clear();
        if (!editable(app, token)) {
            return -1;
        }
        if (!std::isfinite(value) || std::trunc(value) != value || value < -10000 || value > 10000) {
            return fail(translate("Bitte einen gueltigen ganzzahligen Wert eingeben.",
                                  "Please enter a valid integer."));
        }
        if (section == 4 && row == 0) {
            return set_rx_voltage(app, column, static_cast<int>(value));
        }
        if (!valid_cell(draft_, section, row, column) || managed(draft_, section, row)) {
            return fail(translate("Dieses Feld ist schreibgeschuetzt oder nicht vorhanden.",
                                  "This field is read-only or does not exist."));
        }
        auto candidate = draft_;
        const auto field = metadata(app.diagnostics(), candidate, section, row, column);
        if (field.id == 0) {
            return fail(translate("Dieses Feld ist fuer diese Funktion nicht verwendbar.",
                                  "This field is not available for this function."));
        }
        const auto integer = static_cast<int>(value);
        if (integer == field.value) {
            return 0;
        }
        if (!field.accepts(integer)) {
            return fail(translate("Wert oder Auswahl liegt ausserhalb des erlaubten Bereichs.",
                                  "Value or selection is outside the allowed range."));
        }
        if (section == 3) {
            set_logical(candidate, row, column, integer);
        } else {
            auto editor = interface(app.diagnostics(), candidate, section, row, column);
            if (const auto error = editor.submit_value(candidate, integer)) {
                return fail(error);
            }
        }
        draft_ = candidate;
        changed();
        service(app);
        return 0;
    }

    template <typename App>
    int action(const App& app, const std::uint32_t token, const int section, const int row,
               const int action) {
        error_.clear();
        if (!editable(app, token)) {
            return -1;
        }
        if (section < 0 || section > 1 || action < 0 || action > 4 || row < 0 ||
            static_cast<std::size_t>(row) >= std::max<std::size_t>(1, count(draft_, section))) {
            return fail(translate("Ungueltige Zeilenaktion.", "Invalid line action."));
        }
        if (action != 0 && managed(draft_, section, row)) {
            return fail(translate("Kettenmischer-Zeilen sind schreibgeschuetzt.",
                                  "Tank mixer lines are read-only."));
        }
        auto candidate = draft_;
        const auto operation = static_cast<ui::LineAction>(action);
        const auto selected = static_cast<std::size_t>(row);
        const auto result = section == 0
                                ? ui::detail::edit_lines(candidate.inputs, selected, operation)
                                : ui::detail::edit_lines(candidate.mixes, selected, operation);
        if (result.error) {
            return fail(result.error);
        }
        draft_ = candidate;
        changed();
        service(app);
        return 0;
    }

    template <typename App> int apply(App& app, const std::uint32_t token) {
        error_.clear();
        if (live_source_ || !editable(app, token)) {
            return -1;
        }
        if (!status_) {
            return fail(editor_detail::validation_message(status_));
        }
        auto data = app.models().data();
        data.model = draft_;
        firmware::models::Record record{};
        if (!firmware::models::encode(data, app.models().active(), true, 0, record)) {
            if (firmware::features::output_names &&
                (has_output_names(data.model) || data.model.has_switch_label_settings())) {
                return fail(ui::tr::model_names_no_space);
            }
            if (data.model.has_switch_label_settings()) {
                return fail(ui::tr::switch_labels_no_space);
            }
            return fail(
                translate("Modell konnte nicht kodiert werden.", "Could not encode model."));
        }
        if (record != baseline_ && !app.import_editor_model(record)) {
            return fail(
                translate("Modell konnte nicht gespeichert werden. Nativen Fehlerstatus pruefen.",
                          "Could not save model. Check native error status."));
        }
        active_ = false;
        advance_token();
        return 0;
    }

    template <typename App>
    int export_template(const App& app, const std::span<std::int32_t> values) {
        error_.clear();
        if constexpr (firmware::features::x9e) {
            return fail(translate("X9E: Native Modelldatei statt JSON-Template verwenden.",
                                  "X9E: Use a native model file instead of a JSON template."));
        }
        if (!app.models().loaded()) {
            return fail(translate("Modell ist noch nicht geladen.", "Model has not loaded yet."));
        }
        const auto& model = active_ ? draft_ : app.models().data().model;
        if (const auto status = validate(model); !status) {
            return fail(editor_detail::validation_message(status));
        }
        const auto size = model_template::encode(model, values);
        return size ? static_cast<int>(size)
                    : fail(translate("Template konnte nicht exportiert werden.",
                                     "Could not export template."));
    }

    template <typename App>
    int load_template(const App& app, const std::uint32_t token, const std::uint32_t stamp,
                      const std::span<std::int32_t> values) {
        error_.clear();
        if constexpr (firmware::features::x9e) {
            return fail(translate("X9E: Native Modelldatei statt JSON-Template verwenden.",
                                  "X9E: Use a native model file instead of a JSON template."));
        }
        common(app);
        if (token != token_ || stamp != stamp_) {
            return fail(
                translate("Modell oder Entwurf wurde waehrend des Ladens geaendert. Erneut laden.",
                          "Model or draft changed while loading. Load again."));
        }
        if (active_) {
            if (!editable(app, token)) {
                return -1;
            }
        } else if (!app.model_editor_ready()) {
            return fail(translate(
                "HF ausschalten und offene LCD-Eingaben oder Speichervorgaenge abschliessen.",
                "Turn RF off and finish pending LCD edits or storage operations."));
        }
        Model candidate{};
        if (const auto error = model_template::decode(values, candidate)) {
            return fail(error);
        }
        const auto& current = active_ ? draft_ : app.models().data().model;
        candidate.rx_voltage_source = current.rx_voltage_source;
        candidate.rx_voltage_instance = current.rx_voltage_instance;
        candidate.elrs_bind_dashboard = current.elrs_bind_dashboard;
        if (!coretx::detail::valid_tank(candidate.tank)) {
            return fail(translate("Ungueltige Kettenmischer-Einstellungen.",
                                  "Invalid tank mixer settings."));
        }
        Status status{};
        if (candidate.tank.enabled) {
            if constexpr (firmware::features::tankmix) {
                const auto tank = candidate.tank;
                candidate.tank = {};
                status = configure_tank(candidate, tank);
            } else {
                status = {ErrorCode::tank_unavailable, Stage::model, 0};
            }
        }
        if (status) {
            status = validate(candidate);
        }
        if (!status) {
            error_ = editor_detail::validation_message(status);
            const auto section = editor_detail::error_section(status);
            constexpr std::array names{"Inputs", translate("Mischer", "Mixers"), "Outputs",
                                       translate("Virtuelle Schalter", "Virtual switches")};
            error_ += " ";
            error_ += section < 0 ? translate("Modelleinstellungen", "Model settings")
                                  : names[static_cast<std::size_t>(section)];
            error_ += translate(", Zeile ", ", row ") + std::to_string(status.index + 1) + ".";
            return -1;
        }
        if (const auto error = template_availability(app.diagnostics(), candidate);
            !error.empty()) {
            error_ = error;
            return -1;
        }
        auto data = app.models().data();
        data.model = candidate;
        Record record{};
        if (!firmware::models::encode(data, app.models().active(), true, 0, record)) {
            return fail(translate("Template passt nicht in das native Modellformat.",
                                  "Template does not fit the native model format."));
        }
        if (!active_) {
            if (!capture(app, baseline_)) {
                return fail(translate("Aktuelles Modell konnte nicht gelesen werden.",
                                      "Could not read the current model."));
            }
            input_setup_ = app.diagnostics().input_setup();
        }
        draft_ = candidate;
        active_ = true;
        changed();
        service(app);
        return 0;
    }

    template <typename App> void service(const App& app) {
        if (!active_) {
            return;
        }
        if (status_ && app.diagnostics().output_valid()) {
            auto controls = app.diagnostics().prepared().controls;
            controls.trims = draft_.trims;
            if constexpr (firmware::input_profile.trim_buttons) {
                controls.active_switches =
                    (controls.active_switches & ((1U << physical_switch_count) - 1U)) |
                    (std::uint32_t{draft_.trim_switches} << physical_switch_count);
                for (std::size_t i{0}; i < trim_count; ++i) {
                    if ((draft_.trim_switches &
                         (1U << app.diagnostics().setup().mapping[i].physical_index)) != 0) {
                        controls.trims[i] = {};
                    }
                }
            }
            if constexpr (firmware::features::multiswitch) {
                pages_.configure(draft_);
                for (std::size_t page{0}; page < multiswitch_page_count; ++page) {
                    for (std::size_t button{0}; button < multiswitch_function_count; ++button) {
                        (void)pages_.set_manual(
                            page, button,
                            (controls.multiswitch &
                             (1U << (page * multiswitch_function_count + button))) != 0);
                    }
                }
                pages_.update(std::nullopt, std::nullopt, std::nullopt, &controls,
                              preview_.frame.logical, controls.multiswitch);
                controls.multiswitch = pages_.states();
                controls.multiswitch_available = pages_.available();
            }
            preview_ = evaluate(draft_, controls, logical_);
        } else {
            preview_ = {{ErrorCode::control_value, Stage::controls, 0}, {}};
        }
    }

    template <typename App> const char* state(const App& app) {
        common(app);
        const auto& evaluation = active_ ? preview_ : app.diagnostics().evaluation();
        const bool valid =
            static_cast<bool>(evaluation) && app.diagnostics().output_valid() && !conflict(app);
        json_ += ",\"valid\":" + std::to_string(valid) + ",\"channels\":[";
        for (std::size_t i{0}; i < channel_count; ++i) {
            if (i) {
                json_ += ',';
            }
            json_ += std::to_string(ui::detail::to_percent(evaluation.frame.channels[i]));
        }
        json_ += "],\"inputsActive\":[";
        const auto& model = active_ ? draft_ : app.models().data().model;
        for (std::size_t i{0}; i < model.inputs.size(); ++i) {
            if (i) {
                json_ += ',';
            }
            json_ += std::to_string(evaluation.frame.active_input_lines[i]);
        }
        json_ += "],\"mixesActive\":[";
        for (std::size_t i{0}; i < model.mixes.size(); ++i) {
            if (i) {
                json_ += ',';
            }
            json_ += std::to_string(evaluation.frame.active_mix_lines[i]);
        }
        if constexpr (firmware::features::t12 || firmware::features::x9e) {
            const auto& logical = evaluation.frame.logical;
            json_ += "],\"logicalStates\":[";
            for (std::size_t i{0}; i < logical_switch_count; ++i) {
                if (i != 0) {
                    json_ += ',';
                }
                const auto bit = logical_bit(i);
                json_ += (logical.available & bit) == 0 ? "-1"
                         : (logical.active & bit) != 0  ? "1"
                                                        : "0";
            }
            json_ += "]}";
        } else {
            json_ +=
                "],\"logicalAvailable\":" + std::to_string(evaluation.frame.logical.available) +
                ",\"logicalActive\":" + std::to_string(evaluation.frame.logical.active) + "}";
        }
        return json_.c_str();
    }

    template <typename App> const char* snapshot(const App& app) {
        common(app);
        const auto& model = active_ ? draft_ : app.models().data().model;
        if constexpr (firmware::features::output_names) {
            json_ += model.output_dashboard_enabled()
                ? ",\"outputDashboard\":true" : ",\"outputDashboard\":false";
        }
        if constexpr (firmware::features::switch_labels) {
            if (!live_source_ && app.models().loaded()) {
                const auto& labels = model.switch_label_settings();
                json_ += ",\"switchLabels\":{\"enabled\":" + std::to_string(labels.enabled) +
                         ",\"inputs\":[";
                const firmware::SwitchLabelUsage usage{model, app.diagnostics()};
                bool first = true;
                usage.visit([&](const auto, const auto input, const auto position, const bool locked) {
                    if (!first) json_ += ',';
                    first = false;
                    const auto key = SwitchLabels::key(input, position);
                    json_ += "{\"index\":" + std::to_string(key) + ",\"name\":";
                    ui::detail::ConditionLabelBuffer name{};
                    editor_detail::quote(json_, firmware::switch_condition_label(
                        {true, static_cast<std::uint8_t>(input), position}, name));
                    json_ += ",\"references\":[";
                    bool first_reference = true;
                    usage.references(model, input, position, [&](const std::string_view reference) {
                        if (!first_reference) json_ += ',';
                        first_reference = false;
                        editor_detail::quote(json_, reference);
                    });
                    json_ += ']';
                    json_ += ",\"locked\":" + std::to_string(locked);
                    json_ += ",\"text\":";
                    const auto quote_label = [&](const std::string_view text) {
                        MultiSwitchLabel display{};
                        std::ranges::transform(text, display.begin(),
                                               [](char ch) { return ch == '\0' ? ' ' : ch; });
                        editor_detail::quote(json_, {display.data(), text.size()});
                    };
                    quote_label(firmware::switch_label_text(labels.position_text[key]));
                    json_ += ",\"fallback\":";
                    quote_label(firmware::switch_label_text(labels.text[input]));
                    json_ += ",\"assignments\":[";
                    if (locked) {
                        bool first_assignment = true;
                        usage.assignments(model, input, position, [&](const auto page, const auto button,
                                                                     const auto text) {
                            if (!first_assignment) json_ += ',';
                            first_assignment = false;
                            json_ += "{\"name\":\"M" + std::to_string(page + 1) +
                                     std::to_string(button + 1) + "\",\"text\":";
                            quote_label(text);
                            json_ += '}';
                        });
                    }
                    json_ += "]}";
                });
                json_ += "]}";
            }
        }
        if (firmware::features::crsf && app.models().loaded()) {
            json_ += ",\"rxVoltage\":{\"source\":" +
                     std::to_string(std::to_underlying(model.rx_voltage_source)) +
                     ",\"instance\":" + std::to_string(model.rx_voltage_instance) +
                     ",\"cells\":" + std::to_string(firmware::features::crsf_cells && !live_source_) +
                     "}";
        }
        json_ += ",\"sections\":[";
        for (int section{0}; section < 4; ++section) {
            if (section) {
                json_ += ',';
            }
            json_ += "{\"capacity\":" +
                     std::to_string(section == 0   ? max_input_lines
                                    : section == 1 ? max_mix_lines
                                    : section == 2 ? channel_count
                                                   : logical_switch_count) +
                     ",\"rows\":[";
            if (app.models().loaded()) {
                for (std::size_t row{0}; row < count(model, section); ++row) {
                    if (row) {
                        json_ += ',';
                    }
                    json_ += "{\"managed\":" +
                             std::to_string(managed(model, section, static_cast<int>(row)));
                    if constexpr (firmware::features::output_names) {
                        if (section == 2) {
                            json_ += ",\"name\":";
                            editor_detail::quote(json_, output_name_text(model.output_names[row]));
                        }
                    }
                    json_ += ",\"fields\":[";
                    const int columns = section == 0 ? 10 : section == 1 ? 9 : section == 2 ? 4 : 5;
                    for (int column{0}; column < columns; ++column) {
                        if (column) {
                            json_ += ',';
                        }
                        append_field(metadata(app.diagnostics(), model, section,
                                              static_cast<int>(row), column));
                    }
                    json_ += "]}";
                }
            }
            json_ += "]}";
        }
        json_ += "]";
        if (live_source_ || (firmware::features::multiswitch && app.models().loaded())) {
            append_multiswitch(app.diagnostics(), model);
        }
        json_ += "}";
        return json_.c_str();
    }

    template <typename App>
    int set_output_name(const App& app, const std::uint32_t token, const int row,
                        const std::string_view value) {
        error_.clear();
        if (!editable(app, token)) return -1;
        if (!firmware::features::output_names || row < 0 ||
            static_cast<std::size_t>(row) >= draft_.output_names.size() ||
            value.size() > output_name_length ||
            !std::ranges::all_of(value, [](char ch) { return output_name_characters.contains(ch); })) {
            return fail(translate("Ausgangsname: bis zu 6 Buchstaben, Ziffern, Leerzeichen, - oder _.",
                                  "Output name: up to 6 letters, digits, spaces, - or _."));
        }
        OutputName name{};
        std::ranges::copy(value, name.begin());
        std::ranges::fill(std::span{name}.subspan(output_name_text(name).size()), '\0');
        const auto channel = static_cast<std::size_t>(row);
        if (draft_.output_names[channel] != name) {
            draft_.set_output_name(channel, name);
            changed();
            service(app);
        }
        return 0;
    }

    template <typename App>
    int set_output_dashboard(const App& app, const std::uint32_t token, const bool enabled) {
        error_.clear();
        if (!editable(app, token)) return -1;
        if (draft_.output_dashboard_enabled() != enabled) {
            draft_.set_output_dashboard_enabled(enabled);
            changed();
            service(app);
        }
        return 0;
    }

    [[nodiscard]] const char* error() const { return error_.c_str(); }

  private:
    template <typename App>
    int set_rx_voltage(const App& app, const int field, const int value) {
        auto source = draft_.rx_voltage_source;
        auto instance = draft_.rx_voltage_instance;
        if (!firmware::features::crsf || value < 0 || value > 255) {
            return fail(translate("Ungueltige RX-Anzeige.", "Invalid RX display setting."));
        }
        if (field == 0 && value <= std::to_underlying(RxVoltageSource::cells_minimum) &&
            (value <= std::to_underlying(RxVoltageSource::battery) ||
             (firmware::features::crsf_cells && !live_source_))) {
            source = static_cast<RxVoltageSource>(value);
            if (!valid_rx_voltage(source, instance)) {
                instance = 0;
            }
        } else if (field == 1 && source != RxVoltageSource::automatic &&
                   (source == RxVoltageSource::battery ||
                    (firmware::features::crsf_cells && !live_source_)) &&
                   valid_rx_voltage(source, static_cast<std::uint8_t>(value))) {
            instance = static_cast<std::uint8_t>(value);
        } else {
            return fail(translate("Ungueltige RX-Anzeige.", "Invalid RX display setting."));
        }
        if (source == draft_.rx_voltage_source && instance == draft_.rx_voltage_instance) {
            return 0;
        }
        draft_.rx_voltage_source = source;
        draft_.rx_voltage_instance = instance;
        changed();
        service(app);
        return 0;
    }

    MultiSwitchPage* multiswitch_page(const int index) {
        return (live_source_ || firmware::features::multiswitch) && index >= 0 &&
                       static_cast<std::size_t>(index) < draft_.multiswitch.size()
                   ? &draft_.multiswitch[static_cast<std::size_t>(index)]
                   : nullptr;
    }

    int invalid_multiswitch() {
        return fail(translate("Ungueltige MultiSwitch-Einstellung.",
                              "Invalid MultiSwitch setting."));
    }

    void append_multiswitch(const firmware::Diagnostics& diagnostics, const Model& model) {
        if (!live_source_) {
            ui::ValueInput conditions{};
            ui::detail::condition_options(conditions, editor_detail::multiswitch_choices(diagnostics, model),
                                          editor_detail::multiswitch_condition_count,
                                          &firmware::switch_names);
            json_ += ",\"multiswitchConditions\":";
            append_options(conditions);
        }
        json_ += ",\"multiswitch\":[";
        for (std::size_t i{0}; i < model.multiswitch.size(); ++i) {
            if (i) {
                json_ += ',';
            }
            const auto& page = model.multiswitch[i];
            json_ += "{\"address\":" + std::to_string(page.address) +
                     ",\"layout\":" + std::to_string(std::to_underlying(page.layout)) +
                     ",\"buttons\":[";
            for (std::size_t button{0}; button < multiswitch_buttons(page.layout); ++button) {
                if (button) {
                    json_ += ',';
                }
                const auto& control = page.controls[button];
                json_ += "{\"address\":" + std::to_string(control.address()) +
                         ",\"output\":" + std::to_string(control.output() + 1) +
                         ",\"momentary\":" + std::to_string((page.momentary >> button) & 1) +
                         ",\"condition\":" + std::to_string(ui::detail::condition_choice(control.condition())) +
                         ",\"label\":";
                const auto& label = page.labels[button];
                editor_detail::quote(json_, {label.data(), label.size()});
                json_ += '}';
            }
            json_ += "]}";
        }
        json_ += ']';
    }

    static std::string template_availability(const firmware::Diagnostics& diagnostics,
                                             const Model& model) {
        const auto choices = editor_detail::model_switch_choices(diagnostics, model);
        if constexpr (!firmware::input_profile.trim_buttons) {
            if (model.trim_switches != 0) {
                return translate(
                    "Template verwendet Trimmschalter, die dieses Senderprofil nicht "
                    "unterstuetzt.",
                    "Template uses trim switches unsupported by this transmitter profile.");
            }
        }
        const auto condition_available = [&](Condition condition) {
            if (!condition.enabled()) {
                return true;
            }
            if (condition.index() >= switch_count) {
                condition.set_position(SwitchPosition::down);
            }
            return ui::detail::condition_available(condition, choices);
        };
        const auto source_available = [&](const Source& stored) {
            const auto source =
                resolve_source(stored, diagnostics.analog_mask(), diagnostics.switch_mask());
            if (source.kind == SourceKind::analog) {
                return (diagnostics.analog_mask() & (1U << source.index)) != 0;
            }
            if (source.kind == SourceKind::switch_position) {
                if (source.index == dashboard_switch_index) return true;
                if (source.index < switch_count) {
                    return (diagnostics.switch_mask() & (1U << source.index)) != 0;
                }
                return multiswitch_index(source.index) &&
                       (choices.multiswitch & (1U << (source.index - multiswitch_switch_base))) !=
                           0;
            }
            return true;
        };
        const auto lines_available = [&](const auto& lines, const std::string_view name) {
            for (std::size_t i{0}; i < lines.size(); ++i) {
                if (!source_available(lines[i].source) || !condition_available(lines[i].condition)) {
                    return std::string{name} + translate(", Zeile ", ", row ") +
                           std::to_string(i + 1) +
                           translate(": Quelle oder Schalterposition ist im Eingangssetup nicht "
                                     "verfuegbar.",
                                     ": Source or switch position is unavailable in input setup.");
                }
            }
            return std::string{};
        };
        if (auto error = lines_available(model.inputs, "Inputs"); !error.empty()) {
            return error;
        }
        if (auto error = lines_available(model.mixes, translate("Mischer", "Mixers"));
            !error.empty()) {
            return error;
        }
        for (std::size_t i{0}; i < logical_switch_count; ++i) {
            const auto& line = model.logical_switches[i];
            if (line.function == LogicalFunction::disabled) {
                continue;
            }
            const auto operand = [&](const bool second) {
                return condition_available(
                    {true, second ? line.b : line.a, second ? line.position_b : line.position_a});
            };
            const bool available =
                coretx::detail::boolean_function(line.function)
                    ? operand(false) && operand(true)
                    : source_available(line.a < analog_count ? Source{SourceKind::analog, line.a}
                                                             : Source{SourceKind::switch_position,
                                                                      static_cast<std::uint8_t>(
                                                                          line.a - analog_count)});
            if (!available) {
                return translate("Virtueller Schalter V", "Virtual switch V") +
                       std::to_string(i + 1) +
                       translate(": Operand ist im Eingangssetup nicht verfuegbar.",
                                 ": Operand is unavailable in input setup.");
            }
        }
        if (!firmware::features::multiswitch && multiswitch::available(model) != 0) {
            return translate("Template benoetigt das MultiSwitch-Modul.",
                             "Template requires the MultiSwitch module.");
        }
        if (!firmware::features::crsf && model.crsf_dashboard) {
            return translate("Template benoetigt CRSF fuer das Dashboard.",
                             "Template requires CRSF for the dashboard.");
        }
        for (std::size_t page{0}; page < multiswitch_page_count; ++page) {
            if (multiswitch::enabled(model.multiswitch[page])) {
                for (std::size_t button{0}; button < multiswitch_function_count; ++button) {
                    if (!condition_available(model.multiswitch[page].controls[button].condition())) {
                        return "MultiSwitch " + std::to_string(page + 1) +
                               translate(", Taste ", ", button ") + std::to_string(button + 1) +
                               translate(": Schalterposition nicht verfuegbar.",
                                         ": Switch position unavailable.");
                    }
                }
            }
        }
        return {};
    }

    static std::size_t count(const Model& model, const int section) {
        return section == 0   ? model.inputs.size()
               : section == 1 ? model.mixes.size()
               : section == 2 ? channel_count
                              : logical_switch_count;
    }
    static bool valid_cell(const Model& model, const int section, const int row, const int column) {
        return section >= 0 && section < 4 && row >= 0 &&
               static_cast<std::size_t>(row) < count(model, section) && column >= 0 &&
               column < (section == 0   ? 10
                         : section == 1 ? 9
                         : section == 2 ? 4
                                        : 5);
    }
    static bool managed(const Model& model, const int section, const int row) {
        return section == 1 && row >= 0 && static_cast<std::size_t>(row) < model.mixes.size() &&
               model.mixes[static_cast<std::size_t>(row)].role != MixRole::manual;
    }
    template <typename App> static bool capture(const App& app, Record& record) {
        return app.models().loaded() &&
               firmware::models::encode(app.models().data(), app.models().active(), true, 0,
                                        record);
    }
    template <typename App> bool conflict(const App& app) const {
        Record current{};
        return active_ && (!capture(app, current) || current != baseline_ ||
                           app.diagnostics().input_setup() != input_setup_);
    }
    template <typename App> bool editable(const App& app, const std::uint32_t token) {
        if (!active_ || token != token_) {
            fail(translate("Der Modell-Entwurf oder seine Zeilen wurden gewechselt.",
                           "The model draft or its lines changed."));
            return false;
        }
        if (!app.model_editor_ready()) {
            fail(translate(
                "HF ausschalten und offene LCD-Eingaben oder Speichervorgaenge abschliessen.",
                "Turn RF off and finish pending LCD edits or storage operations."));
            return false;
        }
        if (conflict(app)) {
            fail(translate(
                "Modell oder Eingangssetup wurde ausserhalb des Editors geaendert. Entwurf "
                "verwerfen und neu laden.",
                "Model or input setup changed outside the editor. Discard the draft and reload."));
            return false;
        }
        return true;
    }
    void advance_token() {
        if (++token_ == 0) {
            ++token_;
        }
    }
    void changed() {
        advance_token();
        status_ = validate(draft_);
        logical_ = {};
        pages_ = {};
        preview_ = {{ErrorCode::control_value, Stage::controls, 0}, {}};
    }
    int fail(const char* error) {
        error_ = localize_error(error);
        return -1;
    }

    static ui::ModelEditor interface(const firmware::Diagnostics& diagnostics, const Model& model,
                                     const int section, const int row, const int column) {
        ui::ModelEditor editor{};
        editor.open(section == 0   ? ui::Page::inputs
                    : section == 1 ? ui::Page::mixes
                                   : ui::Page::outputs);
        const auto choices = editor_detail::model_switch_choices(diagnostics, model);
        editor.set_sources(diagnostics.analog_mask(), diagnostics.switch_mask(),
                           choices.six_position, choices.multiswitch, choices.middle);
        editor.set_switch_names(firmware::switch_names);
        (void)editor.select_field(model, static_cast<std::size_t>(row),
                                  static_cast<std::uint8_t>(column));
        return editor;
    }
    static ui::ValueInput metadata(const firmware::Diagnostics& diagnostics, const Model& model,
                                   const int section, const int row, const int column) {
        if (section != 3) {
            auto editor = interface(diagnostics, model, section, row, column);
            auto field = editor.value_input(model, true);
            if (field.kind == ui::InputKind::choice &&
                std::none_of(field.options.begin(), field.options.end(),
                             [&](const auto& option) { return option.value == field.value; })) {
                std::string label = translate("Gespeichert (inaktiv): ", "Stored (inactive): ") +
                                    std::to_string(field.value);
                if (column == 0) {
                    label = ui::detail::source_name(
                                ui::detail::select_source(static_cast<int>(field.value), false),
                                &firmware::switch_names) +
                            translate(" (inaktiv)", " (inactive)");
                }
                field.options.push_back({field.value, label});
            }
            return field;
        }
        const auto& line = model.logical_switches[static_cast<std::size_t>(row)];
        ui::ValueInput field{};
        field.id = 1;
        field.kind = ui::InputKind::choice;
        const bool boolean = coretx::detail::boolean_function(line.function);
        if (column == 0) {
            field.value = static_cast<int>(line.function);
            for (std::size_t i{0}; i < firmware::menu_detail::logical_functions.size(); ++i) {
                field.options.push_back({static_cast<std::int64_t>(i),
                                         std::string{firmware::menu_detail::logical_functions[i]}});
            }
        } else if (column == 1 || column == 2) {
            const auto index = column == 1 ? line.a : line.b;
            const auto inverted = column == 1 ? line.inverted_a : line.inverted_b;
            if (boolean) {
                field.value = ui::detail::condition_choice(
                    {true, index, column == 1 ? line.position_a : line.position_b, inverted});
                auto choices = editor_detail::model_switch_choices(diagnostics, model);
                choices.logical &=
                    static_cast<LogicalMask>(~logical_bit(static_cast<std::size_t>(row)));
                ui::detail::condition_options(field, choices, condition_count + 1,
                                              &firmware::switch_names, false);
            } else if (column == 1) {
                ui::detail::comparison_options(field, index, inverted, diagnostics.analog_mask(),
                                               diagnostics.switch_mask(), &firmware::switch_names);
            } else {
                return {};
            }
        } else if (column == 3) {
            if (boolean || line.function == LogicalFunction::disabled) {
                return {};
            }
            field.kind = ui::InputKind::number;
            field.value = ui::detail::to_percent(line.threshold);
            field.minimum = -100;
            field.maximum = 100;
            field.unit = "%";
        } else {
            field.kind = ui::InputKind::toggle;
            field.value = line.inverted;
            field.maximum = 1;
        }
        if (field.kind == ui::InputKind::choice &&
            std::none_of(field.options.begin(), field.options.end(),
                         [&](const auto& option) { return option.value == field.value; })) {
            field.options.push_back(
                {field.value, translate("Gespeichert (inaktiv)", "Stored (inactive)")});
        }
        return field;
    }
    static void set_logical(Model& model, const int row, const int column, const int value) {
        auto& line = model.logical_switches[static_cast<std::size_t>(row)];
        if (column == 0) {
            line.function = static_cast<LogicalFunction>(value);
            line.a = line.b = 0;
            line.position_a = line.position_b = SwitchPosition::up;
            line.inverted_a = line.inverted_b = false;
        } else if (column == 1 || column == 2) {
            const bool boolean = coretx::detail::boolean_function(line.function);
            const auto condition = ui::detail::select_condition(value);
            auto& index = column == 1 ? line.a : line.b;
            auto& position = column == 1 ? line.position_a : line.position_b;
            auto& inverted = column == 1 ? line.inverted_a : line.inverted_b;
            index = boolean ? condition.index()
                            : static_cast<std::uint8_t>((value < 0 ? -value : value) - 1);
            position = boolean ? condition.position() : SwitchPosition::up;
            inverted = boolean ? condition.inverted() : value < 0;
        } else if (column == 3) {
            line.threshold = static_cast<std::int16_t>(ui::detail::from_percent(value));
        } else {
            line.inverted = value != 0;
        }
    }
    void append_field(const ui::ValueInput& field) {
        json_ += "{\"kind\":" + std::to_string(static_cast<int>(field.kind)) +
                 ",\"value\":" + std::to_string(field.value) +
                 ",\"minimum\":" + std::to_string(field.minimum) +
                 ",\"maximum\":" + std::to_string(field.maximum) +
                 ",\"step\":" + std::to_string(field.step) + ",\"unit\":";
        editor_detail::quote(json_, field.unit);
        json_ += ",\"options\":";
        append_options(field);
        json_ += "}";
    }
    void append_options(const ui::ValueInput& field) {
        json_ += "[";
        for (std::size_t i{0}; i < field.options.size(); ++i) {
            if (i) {
                json_ += ',';
            }
            json_ += "[" + std::to_string(field.options[i].value) + ",";
            editor_detail::quote(json_, field.options[i].label);
            json_ += "]";
        }
        json_ += "]";
    }
    template <typename App> void common(const App& app) {
        Record current{};
        const bool loaded = capture(app, current);
        if (current != observed_ || app.diagnostics().input_setup() != observed_inputs_) {
            observed_ = current;
            observed_inputs_ = app.diagnostics().input_setup();
            if (++stamp_ == 0) {
                ++stamp_;
            }
        }
        const auto status = active_ ? status_ : validate(app.models().data().model);
        bool dirty{};
        if (active_) {
            auto data = app.models().data();
            data.model = draft_;
            Record record{};
            dirty = !firmware::models::encode(data, app.models().active(), true, 0, record) ||
                    record != baseline_;
        }
        json_ = "{\"token\":" + std::to_string(token_) + ",\"stamp\":" + std::to_string(stamp_) +
                ",\"active\":" + std::to_string(active_) + ",\"dirty\":" + std::to_string(dirty) +
                ",\"conflict\":" + std::to_string(conflict(app)) +
                ",\"saving\":" + std::to_string(app.models().busy()) +
                ",\"ready\":" + std::to_string(app.model_editor_ready()) +
                ",\"liveSwitchLabelReady\":" +
                    std::to_string(!active_ && app.live_switch_label_ready()) +
                ",\"reviewRequired\":" + std::to_string(app.model_review_required()) +
                ",\"reviewReady\":" + std::to_string(!active_ && app.model_review_ready()) +
                ",\"loaded\":" + std::to_string(loaded) +
                ",\"slot\":" + std::to_string((live_source_ ? live_slot_ : app.models().active()) + 1) +
                ",\"output\":" + std::to_string(static_cast<int>(app.output())) + ",\"name\":";
        const auto& name = live_source_ ? live_source_->name : app.models().data().name;
        editor_detail::quote(json_, std::string_view{name.data(), name.size() - 1});
        if (live_source_) {
            json_ += ",\"rfOutput\":" + std::to_string(static_cast<int>(live_source_->radio.output)) +
                     ",\"afhdsMode\":" + std::to_string(static_cast<int>(live_source_->radio.channel_mode)) +
                     ",\"receiverOutput\":" + std::to_string(static_cast<int>(live_source_->radio.receiver_output));
        }
        json_ += ",\"validation\":{\"section\":" +
                 std::to_string(status ? -1 : editor_detail::error_section(status)) +
                 ",\"row\":" + std::to_string(status.index) + ",\"message\":";
        editor_detail::quote(json_, editor_detail::validation_message(status));
        json_ += "}";
    }

    Model draft_{};
    std::optional<firmware::models::Data> live_source_{};
    std::uint8_t live_slot_{};
    Record baseline_{}, observed_{};
    InputSetup input_setup_{}, observed_inputs_{};
    LogicalState logical_{};
    multiswitch::Pages pages_{};
    Evaluation preview_{};
    Status status_{};
    std::string json_{}, error_{};
    std::uint32_t token_{}, stamp_{};
    bool active_{};
};
} // namespace coretx::web
