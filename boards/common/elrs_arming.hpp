// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/core/controls.hpp"

#include <optional>

namespace coretx::firmware {

class ElrsArmingState {
  public:
    constexpr void reset() noexcept { ready_ = armed_ = false; }
    [[nodiscard]] constexpr bool armed() const noexcept { return armed_; }

    [[nodiscard]] constexpr std::optional<bool>
    update(const ElrsArming& settings, const Controls& controls, const LogicalFrame& logical,
           const bool valid) noexcept {
        if (!settings.switch_mode) {
            reset();
            return std::nullopt;
        }
        const auto condition = settings.condition;
        if (!valid || !condition.enabled() || !coretx::detail::valid_condition(condition)) {
            reset();
            return false;
        }
        if (condition.index() == dashboard_switch_index) {
            reset();
            armed_ = coretx::detail::matches(condition, controls, logical);
            return armed_;
        }
        if (condition.index() >= switch_count + logical_switch_count) {
            reset();
            return false;
        }
        const bool available = condition.index() < switch_count
            ? coretx::detail::physical_condition_available(condition.index(), condition.position(),
                                                            controls)
            : (logical.available & logical_bit(condition.index() - switch_count)) != 0;
        if (!available) {
            reset();
            return false;
        }
        const bool active = coretx::detail::matches(condition, controls, logical);
        if (!active) {
            ready_ = true;
        }
        armed_ = ready_ && active;
        return armed_;
    }

  private:
    bool ready_{};
    bool armed_{};
};

} // namespace coretx::firmware
