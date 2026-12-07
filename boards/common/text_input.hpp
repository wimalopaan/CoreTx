// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>
#include <string_view>

namespace coretx::firmware {

struct TextInput {
    std::uint32_t id{};
    std::string_view label{}, value{}, characters{};
    std::size_t limit{};
    bool fixed_width{};

    [[nodiscard]] constexpr bool accepts(const std::string_view text) const noexcept {
        return id != 0 && text.size() <= limit &&
               std::all_of(text.begin(), text.end(), [this](const char c) {
                   return characters.find(c) != std::string_view::npos;
               });
    }
};

} // namespace coretx::firmware
