// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/core/core.hpp"

namespace coretx::firmware {

inline constexpr std::size_t switch_label_rows = 7;
inline constexpr std::size_t switch_labels_per_page = switch_label_rows * (features::x9e ? 2 : 1);

[[nodiscard]] constexpr std::string_view switch_label_text(const MultiSwitchLabel& label) noexcept {
    const std::string_view text{label.data(), label.size()};
    const auto first = text.find_first_not_of(std::string_view{" \0", 2});
    if (first == text.npos) return {};
    return text.substr(first, text.find_last_not_of(std::string_view{" \0", 2}) - first + 1);
}

template <typename ModelType, typename Visitor>
constexpr std::size_t visit_switch_labels(const ModelType& model, const std::uint32_t mask,
                                          Visitor visit) noexcept {
    std::size_t row{};
    for (std::size_t input{}; input < physical_switch_count; ++input) {
        if (!(mask & (1U << input))) continue;
        const auto first = row;
        if constexpr (features::multiswitch) {
            for (const auto& page : model.multiswitch) {
                if (page.address < 0) continue;
                for (std::size_t button{}; button < multiswitch_buttons(page.layout); ++button) {
                    const auto condition = page.controls[button].condition();
                    if (!condition.enabled() || condition.index() != input) continue;
                    const auto text = switch_label_text(page.labels[button]);
                    if (!text.empty()) visit(row++, input, text, condition);
                }
            }
        }
        if (first == row) {
            if constexpr (requires { model.switch_labels.text; }) {
                visit(row++, input, switch_label_text(model.switch_labels.text[input]), Condition{});
            }
        }
    }
    return row;
}

template <typename ModelType>
[[nodiscard]] constexpr std::size_t switch_label_pages(const ModelType& model,
                                                        const std::uint32_t mask) noexcept {
    if constexpr (features::switch_labels) {
        if (model.switch_labels.enabled) {
            auto rows = static_cast<std::size_t>(std::popcount(mask));
            if constexpr (features::multiswitch) {
                auto matched = mask;
                for (const auto& page : model.multiswitch) {
                    if (page.address < 0) continue;
                    for (std::size_t i{}; i < multiswitch_buttons(page.layout); ++i) {
                        const auto condition = page.controls[i].condition();
                        if (!condition.enabled() || condition.index() >= physical_switch_count ||
                            !(mask & (1U << condition.index())) ||
                            switch_label_text(page.labels[i]).empty()) continue;
                        const auto bit = 1U << condition.index();
                        rows += (matched & bit) == 0;
                        matched &= ~bit;
                    }
                }
            }
            return std::max(std::size_t{1}, (rows + switch_labels_per_page - 1) / switch_labels_per_page);
        }
    }
    return 0;
}

} // namespace coretx::firmware
