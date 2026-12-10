// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/features.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

static_assert(coretx::firmware::features::web_input_help,
              "Enable web input helpers through the build configuration");

namespace coretx::ui {

enum class InputKind : std::uint8_t { none, number, choice, toggle };

struct InputOption {
    std::int64_t value{};
    std::string label{};
    bool operator==(const InputOption &) const = default;
};

struct ValueInput {
    std::uint32_t id{};
    std::string label{}, unit{};
    InputKind kind{};
    std::int64_t value{}, minimum{}, maximum{}, step{1};
    std::uint8_t decimals{};
    std::vector<InputOption> options{};

    [[nodiscard]] bool accepts(const std::int64_t candidate) const noexcept {
        if (id == 0) {
            return false;
        }
        if (kind == InputKind::choice) {
            return std::any_of(options.begin(), options.end(), [candidate](const auto &option) {
                return option.value == candidate;
            });
        }
        return candidate >= minimum && candidate <= maximum &&
               (candidate == value || (step > 0 && (candidate - minimum) % step == 0));
    }
    bool operator==(const ValueInput &) const = default;
};

} // namespace coretx::ui
