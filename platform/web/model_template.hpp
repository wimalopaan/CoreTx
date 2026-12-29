// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/core/core.hpp"
#include "platform/web/translation.hpp"

#include <span>
#include <type_traits>

namespace coretx::web::model_template {
inline constexpr std::size_t capacity = firmware::features::t12 ? 4096 : 2048;

// Separate typed transport for complete models; this is not an EEPROM record.
template <bool Reading> struct Archive {
    std::span<std::int32_t> values;
    std::size_t position{};
    bool good{true};

    template <typename T> void field(T& value, const int minimum, const int maximum) {
        if (!good || position == values.size()) {
            good = false;
            return;
        }
        if constexpr (Reading) {
            if (const auto number = values[position++]; number < minimum || number > maximum) {
                good = false;
            } else if constexpr (requires { value.try_set(number); }) {
                good = value.try_set(number);
            } else {
                value = static_cast<T>(number);
            }
        } else {
            if constexpr (requires { value.value(); }) {
                values[position++] = value.value();
            } else {
                values[position++] = static_cast<std::int32_t>(value);
            }
        }
    }
    void flag(bool& value) { field(value, 0, 1); }
    void condition(Condition& value) {
        auto enabled = value.enabled();
        auto index = value.index();
        auto position = value.position();
        auto inverted = value.inverted();
        flag(enabled);
        field(index, 0, dashboard_switch_index);
        field(position, -1, 7);
        flag(inverted);
        if constexpr (Reading) {
            value = {enabled, index, position, inverted};
        }
    }
    void source(Source& value) {
        field(value.kind, 0, 3);
        field(value.index, 0, dashboard_switch_index);
        flag(value.inverted);
    }
    template <typename Lines> void lines(Lines& lines, const std::size_t limit) {
        auto count = lines.size();
        field(count, 0, static_cast<int>(limit));
        if constexpr (Reading) {
            for (std::size_t i{0}; good && i < count; ++i) {
                good = lines.try_push_back({});
            }
        }
        for (auto& line : lines) {
            field(line.destination, 0, std::is_same_v<Lines, decltype(Model::inputs)> ? 7 : 15);
            source(line.source);
            condition(line.condition);
            if constexpr (std::is_same_v<Lines, decltype(Model::inputs)>) {
                field(line.side, 0, 2);
                field(line.trim, 0, 5);
                field(line.weight_percent, -100, 100);
                field(line.offset_percent, -100, 100);
                field(line.expo_percent, -100, 100);
            } else {
                field(line.multiplex, 0, 2);
                flag(line.carry_trim);
                field(line.weight_percent, -500, 500);
                field(line.offset_percent, -500, 500);
            }
            field(line.curve, 0, 4);
        }
    }
};

template <bool Reading> bool transfer(Archive<Reading>& archive, Model& model, TankMixer& tank) {
    constexpr int legacy_version = firmware::features::t12 ? 2 : 1;
    constexpr int transport_version = firmware::features::t12 ? 4 : 3;
    int version{transport_version};
    archive.field(version, legacy_version, transport_version);
    if (version != legacy_version && version != transport_version) return false;
    archive.lines(model.inputs, max_input_lines);
    archive.lines(model.mixes, max_mix_lines);
    for (auto& output : model.outputs) {
        archive.field(output.minimum_permille, -1500, 1500);
        archive.field(output.maximum_permille, -1500, 1500);
        archive.field(output.subtrim_permille, -1000, 1000);
        archive.flag(output.reversed);
    }
    for (auto& line : model.logical_switches) {
        archive.field(line.function, 0, 10);
        archive.field(line.a, 0, 255);
        archive.field(line.b, 0, 255);
        archive.field(line.position_a, -1, 7);
        archive.field(line.position_b, -1, 7);
        archive.field(line.threshold, -resolution, resolution);
        archive.flag(line.inverted_a);
        archive.flag(line.inverted_b);
        archive.flag(line.inverted);
    }
    for (auto& curve : model.curves) {
        for (auto& x : curve.x) {
            archive.field(x, -99, 99);
        }
        for (auto& y : curve.y) {
            archive.field(y, -100, 100);
        }
    }
    for (auto& channel : model.dashboard_channels) {
        archive.field(channel, 0, 16);
    }
    for (auto& page : model.multiswitch) {
        archive.field(page.address, -1, 255);
        archive.field(page.momentary, 0, 255);
        archive.field(page.layout, 0, 2);
        for (std::size_t button{0}; button < multiswitch_function_count; ++button) {
            auto condition = page.controls[button].condition();
            auto output = page.controls[button].output();
            auto address = page.controls[button].address();
            archive.condition(condition);
            archive.field(output, 0, 7);
            archive.field(address, -1, 255);
            if constexpr (Reading) {
                archive.good = page.controls[button].set_condition(condition) && archive.good;
                archive.good = page.controls[button].set_output(output) && archive.good;
                archive.good = page.controls[button].set_address(address) && archive.good;
            }
            for (auto& ch : page.labels[button]) {
                archive.field(ch, 0, 126);
            }
        }
    }
    bool dashboard = model.crsf_dashboard;
    archive.flag(dashboard);
    model.crsf_dashboard = dashboard;
    bool beep = model.multiswitch_beep;
    archive.flag(beep);
    model.multiswitch_beep = beep;
    for (auto& trim : model.trims) {
        archive.field(trim, -127, 127);
    }
    archive.field(model.trim_switches, 0, 15);
    archive.flag(tank.enabled);
    archive.field(tank.drive_input, 0, 7);
    archive.field(tank.steering_input, 0, 7);
    archive.field(tank.left_channel, 0, 15);
    archive.field(tank.right_channel, 0, 15);
    archive.field(tank.steering_percent, 0, 100);
    archive.field(tank.hysteresis_percent, 0, 100);
    archive.flag(tank.reverse_steering);
    archive.flag(tank.third_motor);
    archive.field(tank.third_channel, 0, 15);
    archive.field(tank.third_curve, 0, 4);
    if (version == transport_version) {
        archive.flag(model.elrs_arming.switch_mode);
        archive.condition(model.elrs_arming.condition);
    } else if constexpr (Reading) {
        model.elrs_arming = {};
    }
    if constexpr (firmware::features::t12) {
        const bool extension = Reading ? archive.position < archive.values.size()
            : model.output_dashboard_enabled() || has_output_names(model);
        if (extension) {
            bool enabled = model.output_dashboard_enabled();
            archive.flag(enabled);
            model.set_output_dashboard_enabled(enabled);
            for (std::size_t channel{}; channel < model.output_names.size(); ++channel) {
                auto name = model.output_names[channel];
                for (auto& ch : name) {
                    archive.field(ch, 0, 126);
                    if (ch != '\0' && !output_name_characters.contains(ch)) return false;
                }
                if constexpr (Reading) model.set_output_name(channel, name);
            }
        }
    }
    return archive.good;
}

inline std::size_t encode(const Model& source, const std::span<std::int32_t> values) {
    auto model = source;
    for (auto i{model.mixes.size()}; i > 0; --i) {
        if (model.mixes[i - 1].role != MixRole::manual) {
            (void)model.mixes.try_erase(i - 1);
        }
    }
    auto tank = model.tank;
    Archive<false> archive{values};
    return transfer(archive, model, tank) ? archive.position : 0;
}

inline const char* decode(const std::span<std::int32_t> values, Model& model) {
    TankMixer tank{};
    Archive<true> archive{values};
    if (!transfer(archive, model, tank) || archive.position != values.size()) {
        return translate("Ungueltige oder unvollstaendige Template-Felder.",
                         "Invalid or incomplete template fields.");
    }
    model.tank = tank;
    return nullptr;
}
} // namespace coretx::web::model_template
