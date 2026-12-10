// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/crsf_menu.hpp"
#include "boards/common/text_input.hpp"
#include "coretx/ui/input_help.hpp"

namespace coretx::firmware {

[[nodiscard]] inline coretx::ui::ValueInput CrsfMenu::value_input(const CrsfClient &client) const {
    namespace cfg = coretx::crsf::config;
    namespace ui = coretx::ui;
    if (!visible_ || client.view_mode() != cfg::Mode::parameters || client.pending_write() ||
        client.command() != cfg::Command::idle || client.error() != cfg::Error::none) {
        return {};
    }
    const auto id = editing_ ? editing_id_ : client.item(selected_);
    const auto parameter = client.parameter(id);
    const auto device = client.selected_device();
    if (!device || !parameter ||
        (!parameter->numeric() && parameter->type != coretx::crsf::CRSF_TEXT_SELECTION)) {
        return {};
    }
    ui::ValueInput field{};
    field.id =
        0x50000000U + (std::uint32_t{device->address} << 8) + id + (editing_ ? 0x10000U : 0U);
    field.label = parameter->name;
    field.unit = parameter->unit;
    field.value = editing_ ? value_ : parameter->value;
    field.minimum = parameter->minimum;
    field.maximum = parameter->maximum;
    field.step = parameter->step;
    field.decimals = parameter->decimals;
    field.kind = parameter->numeric() ? ui::InputKind::number : ui::InputKind::choice;
    const auto scale = crsf_menu_detail::percent_scale(*parameter);
    if (scale != 1) {
        field.value = crsf_menu_detail::whole_percent(field.value, scale);
        field.minimum = std::min(field.minimum / scale + (field.minimum % scale > 0), field.value);
        field.maximum = std::max(field.maximum / scale - (field.maximum % scale < 0), field.value);
        field.step = 1;
        field.decimals = 0;
    }
    if (field.kind == ui::InputKind::choice) {
        for (auto i = parameter->minimum; i <= parameter->maximum; ++i) {
            field.options.push_back({i, std::string{crsf_menu_detail::option(parameter->text, i)}});
        }
    }
    return field;
}

inline const char *CrsfMenu::submit_value(const std::int64_t value, CrsfClient &client,
                                          const TimestampUs now) {
    const auto field = value_input(client);
    if (!field.accepts(value)) {
        return crsf_menu_detail::tr::crsf_invalid;
    }
    if (!editing_) {
        handle(Key::ok, client, now);
    }
    if (!editing_) {
        return crsf_menu_detail::tr::crsf_invalid;
    }
    if (value != field.value) {
        const auto parameter = client.parameter(editing_id_);
        value_ = value * crsf_menu_detail::percent_scale(*parameter);
    }
    handle(Key::ok, client, now);
    if (!editing_) {
        return nullptr;
    }
    const auto error = crsf_menu_detail::error(client.error());
    return error ? error : crsf_menu_detail::tr::crsf_invalid;
}

[[nodiscard]] inline TextInput CrsfMenu::text_input(const CrsfClient &client) const noexcept {
    namespace cfg = coretx::crsf::config;
    if (!visible_ || (client.view_mode() != cfg::Mode::parameters) || client.pending_write() ||
        (client.command() != cfg::Command::idle) || (client.error() != cfg::Error::none)) {
        return {};
    }
    const auto id = editing_ ? editing_id_ : client.item(selected_);
    const auto parameter = client.parameter(id);
    const auto device = client.selected_device();
    if (!device || !parameter || !parameter->editable() ||
        (parameter->type != coretx::crsf::CRSF_STRING)) {
        return {};
    }
    return {0x100000U + (std::uint32_t{device->address} << 8) + id + (editing_ ? 0x10000U : 0U),
            parameter->name, editing_ ? std::string_view{text_.data(), length_} : parameter->text,
            crsf_menu_detail::characters,
            std::min<std::size_t>(parameter->string_limit, cfg::maximum_value_bytes - 1)};
}

inline const char *CrsfMenu::submit_text(const std::string_view text, CrsfClient &client,
                                         const TimestampUs now) noexcept {
    if (!text_input(client).accepts(text)) {
        return crsf_menu_detail::tr::crsf_invalid;
    }
    if (!editing_) {
        handle(Key::ok, client, now);
    }
    text_.fill(0);
    std::copy(text.begin(), text.end(), text_.begin());
    length_ = static_cast<std::uint8_t>(text.size());
    position_ = 0;
    handle(Key::ok_long, client, now);
    if (!editing_) {
        return nullptr;
    }
    const auto error = crsf_menu_detail::error(client.error());
    return error ? error : crsf_menu_detail::tr::crsf_invalid;
}

} // namespace coretx::firmware
