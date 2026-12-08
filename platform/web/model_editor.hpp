// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/menu.hpp"
#include "boards/common/model_codec.hpp"
#include "coretx/radio/multiswitch.hpp"

#include <cmath>
#include <string>

namespace coretx::web {

namespace editor_detail {
inline void quote(std::string &out, const std::string_view text) {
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
        } else
            out += static_cast<char>(ch);
    }
    out += '"';
}

inline const char *validation_message(const Status &status) {
    switch (status.code) {
    case ErrorCode::none:
        return "";
    case ErrorCode::logical_cycle:
        return "Zyklus in den logischen Schaltern.";
    case ErrorCode::logical_settings:
        return "Ungueltige Operanden eines logischen Schalters.";
    case ErrorCode::condition:
        return "Ungueltige Schaltbedingung.";
    case ErrorCode::source:
        return "Ungueltige Quelle.";
    case ErrorCode::output_settings:
        return "Minimum darf Maximum nicht ueberschreiten.";
    case ErrorCode::input_settings:
        return "Ungueltige Eingangseinstellungen.";
    case ErrorCode::mix_settings:
        return "Ungueltige Mischereinstellungen.";
    case ErrorCode::line_order:
        return "Zeilen muessen nach ihrem Ziel gruppiert bleiben.";
    default:
        return error_message(status.code);
    }
}

inline int error_section(const Status &status) {
    if (status.code == ErrorCode::logical_cycle || status.code == ErrorCode::logical_settings)
        return 3;
    return status.stage == Stage::inputs    ? 0
           : status.stage == Stage::mixes   ? 1
           : status.stage == Stage::outputs ? 2
                                            : -1;
}
} // namespace editor_detail

class ModelEditor {
  public:
    void reset() {
        active_ = false;
        error_.clear();
        observed_ = {};
        advance_token();
    }

    template <typename App> int begin(const App &app) {
        error_.clear();
        if (active_)
            return fail("Es ist bereits ein Modell-Entwurf offen.");
        if (!app.model_editor_ready() || !capture(app, baseline_))
            return fail(
                "HF ausschalten und offene LCD-Eingaben oder Speichervorgaenge abschliessen.");
        draft_ = app.models().data().model;
        input_setup_ = app.diagnostics().input_setup();
        active_ = true;
        changed();
        service(app);
        return 0;
    }

    int discard(const std::uint32_t token) {
        error_.clear();
        if (!active_ || token != token_)
            return fail("Der Modell-Entwurf wurde gewechselt.");
        active_ = false;
        advance_token();
        return 0;
    }

    template <typename App>
    int set(const App &app, const std::uint32_t token, const int section, const int row,
            const int column, const double value) {
        error_.clear();
        if (!editable(app, token))
            return -1;
        if (!std::isfinite(value) || std::trunc(value) != value || value < -10000 || value > 10000)
            return fail("Bitte einen gueltigen ganzzahligen Wert eingeben.");
        if (!valid_cell(draft_, section, row, column) || managed(draft_, section, row))
            return fail("Dieses Feld ist schreibgeschuetzt oder nicht vorhanden.");
        auto candidate = draft_;
        const auto field = metadata(app.diagnostics(), candidate, section, row, column);
        if (field.id == 0)
            return fail("Dieses Feld ist fuer diese Funktion nicht verwendbar.");
        const auto integer = static_cast<int>(value);
        if (integer == field.value)
            return 0;
        if (!field.accepts(integer))
            return fail("Wert oder Auswahl liegt ausserhalb des erlaubten Bereichs.");
        if (section == 3)
            set_logical(candidate, row, column, integer);
        else {
            auto editor = interface(app.diagnostics(), candidate, section, row, column);
            if (const auto error = editor.submit_value(candidate, integer))
                return fail(error);
        }
        draft_ = candidate;
        changed();
        service(app);
        return 0;
    }

    template <typename App>
    int action(const App &app, const std::uint32_t token, const int section, const int row,
               const int action) {
        error_.clear();
        if (!editable(app, token))
            return -1;
        if (section < 0 || section > 1 || action < 0 || action > 4 || row < 0 ||
            static_cast<std::size_t>(row) >= std::max<std::size_t>(1, count(draft_, section)))
            return fail("Ungueltige Zeilenaktion.");
        if (action != 0 && managed(draft_, section, row))
            return fail("Kettenmischer-Zeilen sind schreibgeschuetzt.");
        auto candidate = draft_;
        const auto operation = static_cast<ui::LineAction>(action);
        const auto selected = static_cast<std::size_t>(row);
        const auto result = section == 0
                                ? ui::detail::edit_lines(candidate.inputs, selected, operation)
                                : ui::detail::edit_lines(candidate.mixes, selected, operation);
        if (result.error)
            return fail(result.error);
        draft_ = candidate;
        changed();
        service(app);
        return 0;
    }

    template <typename App> int apply(App &app, const std::uint32_t token) {
        error_.clear();
        if (!editable(app, token))
            return -1;
        if (!status_)
            return fail(editor_detail::validation_message(status_));
        auto data = app.models().data();
        data.model = draft_;
        firmware::models::Record record{};
        if (!firmware::models::encode(data, app.models().active(), true, 0, record))
            return fail("Modell konnte nicht kodiert werden.");
        if (record != baseline_ && !app.import_editor_model(record))
            return fail("Modell konnte nicht gespeichert werden. Nativen Fehlerstatus pruefen.");
        active_ = false;
        advance_token();
        return 0;
    }

    template <typename App> void service(const App &app) {
        if (!active_)
            return;
        if (status_ && app.diagnostics().output_valid()) {
            auto controls = app.diagnostics().prepared().controls;
            if constexpr (firmware::features::multiswitch) {
                pages_.configure(draft_);
                for (std::size_t page = 0; page < multiswitch_page_count; ++page)
                    for (std::size_t button = 0; button < multiswitch_function_count; ++button)
                        (void)pages_.set_manual(
                            page, button,
                            (controls.multiswitch &
                             (1U << (page * multiswitch_function_count + button))) != 0);
                pages_.update(std::nullopt, std::nullopt, std::nullopt, &controls,
                              preview_.frame.logical, controls.multiswitch);
                controls.multiswitch = pages_.states();
                controls.multiswitch_available = pages_.available();
            }
            preview_ = evaluate(draft_, controls, logical_);
        } else
            preview_ = {{ErrorCode::control_value, Stage::controls, 0}, {}};
    }

    template <typename App> const char *state(const App &app) {
        common(app);
        const auto &evaluation = active_ ? preview_ : app.diagnostics().evaluation();
        const bool valid =
            static_cast<bool>(evaluation) && app.diagnostics().output_valid() && !conflict(app);
        json_ += ",\"valid\":" + std::to_string(valid) + ",\"channels\":[";
        for (std::size_t i = 0; i < channel_count; ++i) {
            if (i)
                json_ += ',';
            json_ += std::to_string(ui::detail::to_percent(evaluation.frame.channels[i]));
        }
        json_ += "],\"inputsActive\":[";
        const auto &model = active_ ? draft_ : app.models().data().model;
        for (std::size_t i = 0; i < model.inputs.size(); ++i) {
            if (i)
                json_ += ',';
            json_ += std::to_string(evaluation.frame.active_input_lines[i]);
        }
        json_ += "],\"mixesActive\":[";
        for (std::size_t i = 0; i < model.mixes.size(); ++i) {
            if (i)
                json_ += ',';
            json_ += std::to_string(evaluation.frame.active_mix_lines[i]);
        }
        json_ += "],\"logicalAvailable\":" + std::to_string(evaluation.frame.logical.available) +
                 ",\"logicalActive\":" + std::to_string(evaluation.frame.logical.active) + "}";
        return json_.c_str();
    }

    template <typename App> const char *snapshot(const App &app) {
        common(app);
        const auto &model = active_ ? draft_ : app.models().data().model;
        json_ += ",\"sections\":[";
        for (int section = 0; section < 4; ++section) {
            if (section)
                json_ += ',';
            json_ += "{\"capacity\":" +
                     std::to_string(section == 0   ? max_input_lines
                                    : section == 1 ? max_mix_lines
                                    : section == 2 ? channel_count
                                                   : logical_switch_count) +
                     ",\"rows\":[";
            if (app.models().loaded())
                for (std::size_t row = 0; row < count(model, section); ++row) {
                    if (row)
                        json_ += ',';
                    json_ += "{\"managed\":" +
                             std::to_string(managed(model, section, static_cast<int>(row))) +
                             ",\"fields\":[";
                    const int columns = section == 0 ? 10 : section == 1 ? 9 : section == 2 ? 4 : 5;
                    for (int column = 0; column < columns; ++column) {
                        if (column)
                            json_ += ',';
                        append_field(metadata(app.diagnostics(), model, section,
                                              static_cast<int>(row), column));
                    }
                    json_ += "]}";
                }
            json_ += "]}";
        }
        json_ += "]}";
        return json_.c_str();
    }

    [[nodiscard]] const char *error() const { return error_.c_str(); }

  private:
    using Record = firmware::models::Record;

    static std::size_t count(const Model &model, const int section) {
        return section == 0   ? model.inputs.size()
               : section == 1 ? model.mixes.size()
               : section == 2 ? channel_count
                              : logical_switch_count;
    }
    static bool valid_cell(const Model &model, const int section, const int row, const int column) {
        return section >= 0 && section < 4 && row >= 0 &&
               static_cast<std::size_t>(row) < count(model, section) && column >= 0 &&
               column < (section == 0   ? 10
                         : section == 1 ? 9
                         : section == 2 ? 4
                                        : 5);
    }
    static bool managed(const Model &model, const int section, const int row) {
        return section == 1 && row >= 0 && static_cast<std::size_t>(row) < model.mixes.size() &&
               model.mixes[static_cast<std::size_t>(row)].role != MixRole::manual;
    }
    template <typename App> static bool capture(const App &app, Record &record) {
        return app.models().loaded() &&
               firmware::models::encode(app.models().data(), app.models().active(), true, 0,
                                        record);
    }
    template <typename App> bool conflict(const App &app) const {
        Record current{};
        return active_ && (!capture(app, current) || current != baseline_ ||
                           app.diagnostics().input_setup() != input_setup_);
    }
    template <typename App> bool editable(const App &app, const std::uint32_t token) {
        if (!active_ || token != token_) {
            fail("Der Modell-Entwurf oder seine Zeilen wurden gewechselt.");
            return false;
        }
        if (!app.model_editor_ready()) {
            fail("HF ausschalten und offene LCD-Eingaben oder Speichervorgaenge abschliessen.");
            return false;
        }
        if (conflict(app)) {
            fail("Modell oder Eingangssetup wurde ausserhalb des Editors geaendert. Entwurf "
                 "verwerfen und neu laden.");
            return false;
        }
        return true;
    }
    void advance_token() {
        if (++token_ == 0)
            ++token_;
    }
    void changed() {
        advance_token();
        status_ = validate(draft_);
        logical_ = {};
        pages_ = {};
        preview_ = {{ErrorCode::control_value, Stage::controls, 0}, {}};
    }
    int fail(const char *error) {
        error_ = error;
        return -1;
    }

    static ui::Interface interface(const firmware::Diagnostics &diagnostics, const Model &model,
                                   const int section, const int row, const int column) {
        ui::Interface editor{};
        editor.open(section == 0   ? ui::Page::inputs
                    : section == 1 ? ui::Page::mixes
                                   : ui::Page::outputs);
        const auto choices = firmware::menu_detail::switch_choices(
            diagnostics, firmware::features::multiswitch ? multiswitch::available(model) : 0);
        editor.set_sources(diagnostics.analog_mask(), choices.switches, choices.six_position,
                           choices.multiswitch, choices.middle);
        editor.set_switch_names(firmware::switch_names);
        (void)editor.select_field(model, static_cast<std::size_t>(row),
                                  static_cast<std::uint8_t>(column));
        return editor;
    }
    static ui::ValueInput metadata(const firmware::Diagnostics &diagnostics, const Model &model,
                                   const int section, const int row, const int column) {
        if (section != 3) {
            auto editor = interface(diagnostics, model, section, row, column);
            auto field = editor.value_input(model, true);
            if (field.kind == ui::InputKind::choice &&
                std::none_of(field.options.begin(), field.options.end(),
                             [&](const auto &option) { return option.value == field.value; })) {
                std::string label = "Gespeichert (inaktiv): " + std::to_string(field.value);
                if (column == 0)
                    label = ui::detail::source_name(
                                ui::detail::select_source(static_cast<int>(field.value), false),
                                &firmware::switch_names) +
                            " (inaktiv)";
                field.options.push_back({field.value, label});
            }
            return field;
        }
        const auto &line = model.logical_switches[static_cast<std::size_t>(row)];
        ui::ValueInput field{};
        field.id = 1;
        field.kind = ui::InputKind::choice;
        const bool boolean = coretx::detail::boolean_function(line.function);
        if (column == 0) {
            field.value = static_cast<int>(line.function);
            for (std::size_t i = 0; i < firmware::menu_detail::logical_functions.size(); ++i)
                field.options.push_back({static_cast<std::int64_t>(i),
                                         std::string{firmware::menu_detail::logical_functions[i]}});
        } else if (column == 1 || column == 2) {
            const auto index = column == 1 ? line.a : line.b;
            const auto inverted = column == 1 ? line.inverted_a : line.inverted_b;
            if (boolean) {
                field.value = ui::detail::condition_choice(
                    {true, index, column == 1 ? line.position_a : line.position_b, inverted});
                auto choices = firmware::menu_detail::switch_choices(
                    diagnostics,
                    firmware::features::multiswitch ? multiswitch::available(model) : 0);
                choices.logical = 0;
                for (std::size_t i = 0; i < logical_switch_count; ++i)
                    if (i != static_cast<std::size_t>(row) &&
                        model.logical_switches[i].function != LogicalFunction::disabled)
                        choices.logical |= static_cast<std::uint8_t>(1U << i);
                ui::detail::condition_options(field, choices, condition_count,
                                              &firmware::switch_names, false);
            } else if (column == 1) {
                field.value = (inverted ? -1 : 1) * (index + 1);
                for (std::size_t i = 0; i < analog_count + switch_count; ++i) {
                    const auto choices = firmware::menu_detail::switch_choices(diagnostics);
                    if (i < analog_count ? (diagnostics.analog_mask() & (1U << i)) == 0
                                         : (choices.switches & (1U << (i - analog_count))) == 0)
                        continue;
                    const Source source{
                        i < analog_count ? SourceKind::analog : SourceKind::switch_position,
                        static_cast<std::uint8_t>(i < analog_count ? i : i - analog_count)};
                    const auto label = ui::detail::source_name(source, &firmware::switch_names);
                    const auto value = static_cast<std::int64_t>(i + 1);
                    field.options.push_back({value, label});
                    field.options.push_back({-value, "-" + label});
                }
            } else
                return {};
        } else if (column == 3) {
            if (boolean || line.function == LogicalFunction::disabled)
                return {};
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
                         [&](const auto &option) { return option.value == field.value; }))
            field.options.push_back({field.value, "Gespeichert (inaktiv)"});
        return field;
    }
    static void set_logical(Model &model, const int row, const int column, const int value) {
        auto &line = model.logical_switches[static_cast<std::size_t>(row)];
        if (column == 0) {
            line.function = static_cast<LogicalFunction>(value);
            line.a = line.b = 0;
            line.position_a = line.position_b = SwitchPosition::up;
            line.inverted_a = line.inverted_b = false;
        } else if (column == 1 || column == 2) {
            const bool boolean = coretx::detail::boolean_function(line.function);
            const auto condition = ui::detail::select_condition(value);
            auto &index = column == 1 ? line.a : line.b;
            auto &position = column == 1 ? line.position_a : line.position_b;
            auto &inverted = column == 1 ? line.inverted_a : line.inverted_b;
            index = boolean ? condition.index
                            : static_cast<std::uint8_t>((value < 0 ? -value : value) - 1);
            position = boolean ? condition.position : SwitchPosition::up;
            inverted = boolean ? condition.inverted : value < 0;
        } else if (column == 3)
            line.threshold = static_cast<std::int16_t>(ui::detail::from_percent(value));
        else
            line.inverted = value != 0;
    }
    void append_field(const ui::ValueInput &field) {
        json_ += "{\"kind\":" + std::to_string(static_cast<int>(field.kind)) +
                 ",\"value\":" + std::to_string(field.value) +
                 ",\"minimum\":" + std::to_string(field.minimum) +
                 ",\"maximum\":" + std::to_string(field.maximum) +
                 ",\"step\":" + std::to_string(field.step) + ",\"unit\":";
        editor_detail::quote(json_, field.unit);
        json_ += ",\"options\":[";
        for (std::size_t i = 0; i < field.options.size(); ++i) {
            if (i)
                json_ += ',';
            json_ += "[" + std::to_string(field.options[i].value) + ",";
            editor_detail::quote(json_, field.options[i].label);
            json_ += "]";
        }
        json_ += "]}";
    }
    template <typename App> void common(const App &app) {
        Record current{};
        const bool loaded = capture(app, current);
        if (current != observed_ || app.diagnostics().input_setup() != observed_inputs_) {
            observed_ = current;
            observed_inputs_ = app.diagnostics().input_setup();
            if (++stamp_ == 0)
                ++stamp_;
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
                ",\"loaded\":" + std::to_string(loaded) +
                ",\"slot\":" + std::to_string(app.models().active() + 1) +
                ",\"output\":" + std::to_string(static_cast<int>(app.output())) + ",\"name\":";
        const auto &name = app.models().data().name;
        editor_detail::quote(json_, std::string_view{name.data(), name.size() - 1});
        json_ += ",\"validation\":{\"section\":" +
                 std::to_string(status ? -1 : editor_detail::error_section(status)) +
                 ",\"row\":" + std::to_string(status.index) + ",\"message\":";
        editor_detail::quote(json_, editor_detail::validation_message(status));
        json_ += "}";
    }

    Model draft_{};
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
