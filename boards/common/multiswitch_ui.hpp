// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/switch_names.hpp"
#include "coretx/radio/multiswitch.hpp"
#include "coretx/ui/translation.hpp"
#include "coretx/ui/ui.hpp"

namespace coretx::firmware {

inline constexpr int multiswitch_header_height = 8;

struct InputContext {
    bool active{};
    std::uint8_t momentary{};
    bool taps{};
    bool long_back{};
    std::int16_t vra{}, vrb{};
    bool jog_enabled{};
    MultiSwitchLayout layout{MultiSwitchLayout::rows2_columns4};
};

struct MultiSwitchRect {
    int left, top, width, height;
};

[[nodiscard]] constexpr MultiSwitchRect multiswitch_rect(const MultiSwitchLayout layout,
                                                         const std::size_t i) noexcept {
    if constexpr (features::x9e) {
        const auto columns = layout == MultiSwitchLayout::rows2_columns4 ? 4 : 2;
        const auto cell = static_cast<int>(i);
        const int stride = coretx::ui::Framebuffer::width / columns;
        const int height = layout == MultiSwitchLayout::rows1_columns2 ? 35 : 17;
        return {1 + (cell % columns) * stride, 14 + (cell / columns) * 18, stride - 2, height};
    }
    const unsigned column_shift = layout == MultiSwitchLayout::rows2_columns4 ? 5 : 6;
    const auto offset = static_cast<unsigned>(i) << column_shift;
    const int width = (1 << column_shift) - 2;
    const int height = layout == MultiSwitchLayout::rows1_columns2 ? 35 : 17;
    return {1 + static_cast<int>(offset % 128), 14 + static_cast<int>(offset / 128) * 18, width,
            height};
}

[[nodiscard]] constexpr std::optional<std::size_t>
multiswitch_at(const int x, const int y,
               const MultiSwitchLayout layout = MultiSwitchLayout::rows2_columns4) noexcept {
    for (std::size_t i{0}; i < multiswitch_buttons(layout); ++i) {
        const auto rect = multiswitch_rect(layout, i);
        if ((x >= rect.left) && (x < rect.left + rect.width) && (y >= rect.top) &&
            (y < rect.top + rect.height)) {
            return i;
        }
    }
    return std::nullopt;
}

[[nodiscard]] constexpr std::string_view multiswitch_label(const MultiSwitchLabel& label,
                                                           MultiSwitchLabel& buffer,
                                                           const std::size_t index) noexcept {
    for (std::size_t i{0}; i < label.size(); ++i) {
        buffer[i] = label[i] == 0 ? ' ' : label[i];
    }
    std::size_t first{}, last = buffer.size();
    while ((first < last) && (buffer[first] == ' '))
        ++first;
    while ((last > first) && (buffer[last - 1] == ' '))
        --last;
    if (first == last) {
        buffer[0] = static_cast<char>('1' + index);
        return {buffer.data(), 1};
    }
    return {buffer.data() + first, last - first};
}

[[nodiscard]] constexpr std::string_view
switch_condition_label(const Condition& condition,
                       coretx::ui::detail::ConditionLabelBuffer& buffer) noexcept {
    return coretx::ui::detail::condition_label(condition, buffer, switch_names);
}

// MultiSwitch controls encode physical switches and LS1 through LS8 only.
#if defined(CORETX_KL16_FLASH_OPTIMIZATIONS) && CORETX_KL16_FLASH_OPTIMIZATIONS && CORETX_MULTISWITCH
[[gnu::used, gnu::section(".kl16_early_rodata")]]
#endif
inline constexpr auto multiswitch_source_names = [] {
    std::array<std::array<char, 3>, switch_count> names{};
    for (std::size_t i{}; i < names.size(); ++i) {
        std::ranges::copy(switch_names[i].substr(0, names[i].size()), names[i].begin());
    }
    return names;
}();

#if defined(CORETX_KL16_FLASH_OPTIMIZATIONS) && CORETX_KL16_FLASH_OPTIMIZATIONS && CORETX_MULTISWITCH
[[gnu::used, gnu::section(".kl16_early_rodata")]]
#endif
inline constexpr char multiswitch_source_positions[] = "^-v123456";

[[nodiscard]] constexpr std::string_view
multiswitch_source_label(const Condition& condition,
                         coretx::ui::detail::ConditionLabelBuffer& buffer) noexcept {
    const auto index = condition.index();
    const auto position = static_cast<unsigned>(static_cast<int>(condition.position()) + 1);
    const bool logical = index >= switch_count;
    auto* out = buffer.data();
    *out = '!';
    out += condition.inverted() != (logical && position == 0);
    if (logical) {
        *out++ = 'L';
        *out++ = static_cast<char>('1' + index - switch_count);
    } else {
        const auto& name = multiswitch_source_names[index];
        if (name[0] == '\0' || position >= sizeof(multiswitch_source_positions) - 1) {
            *out++ = '?';
        } else {
            for (const auto letter : name) {
                if (letter != '\0') {
                    *out++ = letter;
                }
            }
            *out++ = multiswitch_source_positions[position];
        }
    }
    return {buffer.data(), out};
}

// Keep the tile renderer separate from the sender's render dispatch to save flash.
[[gnu::noinline]] constexpr void
render_multiswitch(const MultiSwitchPage& page, const std::size_t slot,
                   const std::uint8_t switches, const std::optional<std::size_t> selected,
                   coretx::ui::Framebuffer& display, const bool direct_control = false) noexcept {
    display.compact();
    const bool active = selected.has_value() || direct_control;
    if (active) {
        display.rectangle(0, 0, coretx::ui::Framebuffer::width, multiswitch_header_height);
    }
    display.text(0, 0, coretx::ui::tr::multiswitch_page_header, !active);
    const char page_number = static_cast<char>('1' + slot);
    display.text(47, 0, {&page_number, 1}, !active);
    display.number(coretx::ui::Framebuffer::width - 1, 0, page.address, !active);
    for (std::size_t i{0}; i < multiswitch_buttons(page.layout); ++i) {
        const auto [left, top, width, height] = multiswitch_rect(page.layout, i);
        const bool on = (switches & (1U << i)) != 0;
        const bool momentary = (page.momentary & (1U << i)) != 0;
        const int layers = momentary ? 4 : 2;
        for (int layer = 0; layer < layers; ++layer) {
            const bool ink = layer == 0 || (on != (layer == 2));
            display.rectangle(left + layer, top + layer, width - 2 * layer,
                              height - 2 * layer, ink);
        }
        MultiSwitchLabel label_buffer{};
        const auto label = multiswitch_label(page.labels[i], label_buffer, i);
        const auto condition = page.controls[i].condition();
        const int offset = (height - 17) / 2;
        display.text(left + width / 2 - static_cast<int>(label.size()) * 2,
                     top + offset + (condition.enabled() ? 3 : 4), label, !on);
        if (condition.enabled()) {
            coretx::ui::detail::ConditionLabelBuffer condition_buffer{};
            const auto source = multiswitch_source_label(condition, condition_buffer);
            display.text(left + width / 2 - static_cast<int>(source.size()) * 2, top + offset + 9,
                         source, !on);
        } else if (selected == i) {
            display.rectangle(left + 4, top + offset + 12, width - 8, 1, !on);
        }
    }
    display.compact(false);
}

constexpr void highlight_multiswitch(const MultiSwitchLayout layout, const std::size_t index,
                                     coretx::ui::Framebuffer& display) noexcept {
    const auto rect = multiswitch_rect(layout, index);
    display.invert(rect.left, rect.top, rect.width, rect.height);
}

} // namespace coretx::firmware
