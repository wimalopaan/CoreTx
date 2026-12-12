// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/button_navigation.hpp"

namespace coretx::t12 {

[[nodiscard]] constexpr std::uint8_t trim_buttons(const std::uint8_t sample) noexcept {
    return static_cast<std::uint8_t>(((sample & 0x03U) << 6U) | ((sample & 0x0CU) << 2U) |
                                     ((sample & 0x30U) >> 2U) | ((sample & 0xC0U) >> 6U));
}

class Navigation : public firmware::ButtonNavigation {
  public:
    [[nodiscard]] constexpr std::uint8_t trims() const noexcept {
        return trim_buttons(firmware::ButtonNavigation::trims());
    }
};

} // namespace coretx::t12
