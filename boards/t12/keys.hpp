// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/ui/input.hpp"
#include "coretx/utility/time.hpp"

#include <bit>

namespace coretx::t12 {

using coretx::literals::operator""_us;

[[nodiscard]] constexpr std::uint8_t trim_buttons(const std::uint8_t sample) noexcept {
    return static_cast<std::uint8_t>(((sample & 0x03U) << 6U) | ((sample & 0x0CU) << 2U) |
                                     ((sample & 0x30U) >> 2U) | ((sample & 0xC0U) >> 6U));
}

class Navigation {
    using Key = firmware::Key;

  public:
    [[nodiscard]] constexpr Key service(const TimestampUs now, const std::uint8_t buttons,
                                        const std::uint8_t trims) noexcept {
        if (buttons != candidate_ || trims != trim_candidate_) {
            if (buttons != candidate_) {
                candidate_ = buttons;
                changed_ = now;
                if (std::popcount(buttons) > 1) {
                    suppressed_ = true;
                }
            }
            if (trims != trim_candidate_) {
                trim_candidate_ = trims;
                trim_changed_ = now;
            }
        }
        if ((now - trim_changed_) >= 20'000_us) {
            trims_ = trim_candidate_;
        }
        if ((now - changed_) < 20'000_us) {
            return Key::none;
        }
        if (suppressed_) {
            if (buttons == 0) {
                suppressed_ = false;
                held_ = 0;
            }
            return Key::none;
        }
        if (buttons != held_) {
            const auto released = held_;
            const bool short_press = !long_sent_ && buttons == 0;
            held_ = buttons;
            pressed_ = repeated_ = now;
            long_sent_ = false;
            if (short_press && released == 1) {
                return Key::cancel;
            }
            if (short_press && released == 2) {
                return Key::ok;
            }
            return direction();
        }
        if (!long_sent_ && (held_ == 1 || held_ == 2) && (now - pressed_) >= 800'000_us) {
            long_sent_ = true;
            return held_ == 1 ? Key::cancel_long : Key::ok_long;
        }
        if ((now - pressed_) >= 400'000_us && (now - repeated_) >= 100'000_us) {
            repeated_ = now;
            return direction();
        }
        return Key::none;
    }

    [[nodiscard]] constexpr bool ok_held() const noexcept {
        return held_ == 2 && candidate_ == 2 && !suppressed_;
    }
    [[nodiscard]] constexpr std::uint8_t trims() const noexcept {
        return trim_buttons(static_cast<std::uint8_t>(trims_ & trim_candidate_));
    }

  private:
    [[nodiscard]] constexpr Key direction() const noexcept {
        switch (held_) {
        case 4:
        case 16:
            return Key::up;
        case 8:
        case 32:
            return Key::down;
        default:
            return Key::none;
        }
    }
    TimestampUs changed_{}, trim_changed_{}, pressed_{}, repeated_{};
    std::uint8_t candidate_{}, held_{}, trim_candidate_{}, trims_{};
    bool long_sent_{}, suppressed_{};
};

} // namespace coretx::t12
