// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/core/input_setup.hpp"

namespace coretx::t12 {
[[nodiscard]] constexpr InputSetup input_defaults() noexcept {
    InputSetup setup{true};
    setup.modes[0] = setup.modes[3] = InputMode::three_position;
    setup.set_digital_mode(0, DigitalInputMode::two_position);
    setup.set_digital_mode(1, DigitalInputMode::two_position);
    setup.external_module = false;
    return setup;
}
} // namespace coretx::t12
