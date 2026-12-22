// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/ui/input.hpp"
#include "coretx/utility/time.hpp"

#include <bit>

namespace coretx::firmware {

using coretx::literals::operator""_us;

enum class ButtonOrder { cancel_first, down_first, cancel_first_page, pocket };

namespace button_detail {
inline constexpr auto debounce = 20'000_us;
inline constexpr std::uint8_t menu_mask = 64;
inline constexpr unsigned pocket_shortcut_shift = 4;

// Scanners still own debouncing and ambiguity handling. This consumes a stable single key.
template <ButtonOrder Order> class Press {
  public:
    [[nodiscard]] constexpr Key service(const TimestampUs now, const std::uint8_t key,
                                        const bool allow_short = true) noexcept {
        if (key != held_) {
            const auto released = held_;
            const bool short_press = allow_short && !long_sent_ && key == 0;
            held_ = key;
            pressed_ = repeated_ = now;
            long_sent_ = false;
            if (short_press && released == back) {
                return Key::cancel;
            }
            if (short_press && released == ok) {
                return Key::ok;
            }
            if constexpr (Order == ButtonOrder::cancel_first_page) {
                if (key == 8) {
                    return Key::page;
                }
                if (key == menu_mask) {
                    return Key::menu;
                }
            }
            if constexpr (Order == ButtonOrder::pocket) {
                switch (key) {
                case 1U << pocket_shortcut_shift: return Key::radio_setup;
                case 2U << pocket_shortcut_shift: return Key::model_setup;
                case 4U << pocket_shortcut_shift: return Key::telemetry;
                default: break;
                }
            }
            return direction();
        }
        if (!long_sent_ && (held_ == back || held_ == ok) && (now - pressed_) >= 800'000_us) {
            long_sent_ = true;
            return held_ == back ? Key::cancel_long : Key::ok_long;
        }
        if ((now - pressed_) >= 400'000_us && (now - repeated_) >= 100'000_us) {
            repeated_ = now;
            return direction();
        }
        return Key::none;
    }

    [[nodiscard]] constexpr std::uint8_t held() const noexcept { return held_; }
    constexpr void clear_held() noexcept { held_ = 0; }
    [[nodiscard]] constexpr bool ok_held(const std::uint8_t candidate) const noexcept {
        return held_ == ok && candidate == ok;
    }

  private:
    inline static constexpr bool down_first = Order == ButtonOrder::down_first;
    inline static constexpr std::uint8_t back = down_first ? 8 : 1;
    inline static constexpr std::uint8_t ok = down_first ? 4 : 2;

    [[nodiscard]] constexpr Key direction() const noexcept {
        if constexpr (down_first) {
            return held_ == 1 ? Key::down : held_ == 2 ? Key::up : Key::none;
        } else {
            switch (held_) {
            case 4:
                return Order == ButtonOrder::pocket ? Key::page_back : Key::up;
            case 8:
                return Order == ButtonOrder::pocket ? Key::page
                       : Order == ButtonOrder::cancel_first_page ? Key::none : Key::down;
            case 16:
                return Order == ButtonOrder::pocket ? Key::none : Key::up;
            case 32:
                return Order == ButtonOrder::pocket ? Key::none : Key::down;
            default:
                return Key::none;
            }
        }
    }

    TimestampUs pressed_{}, repeated_{};
    std::uint8_t held_{};
    bool long_sent_{};
};
} // namespace button_detail

template <ButtonOrder Order> class BasicButtonNavigation {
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
        if ((now - trim_changed_) >= button_detail::debounce) {
            trims_ = trim_candidate_;
        }
        if ((now - changed_) < button_detail::debounce) {
            return Key::none;
        }
        if (suppressed_) {
            if (buttons == 0) {
                suppressed_ = false;
                press_.clear_held();
            }
            return Key::none;
        }
        return press_.service(now, buttons);
    }

    [[nodiscard]] constexpr bool ok_held() const noexcept {
        return press_.ok_held(candidate_) && !suppressed_;
    }
    [[nodiscard]] constexpr std::uint8_t trims() const noexcept {
        return static_cast<std::uint8_t>(trims_ & trim_candidate_);
    }

  private:
    button_detail::Press<Order> press_{};
    TimestampUs changed_{}, trim_changed_{};
    std::uint8_t candidate_{}, trim_candidate_{}, trims_{};
    bool suppressed_{};
};

using ButtonNavigation = BasicButtonNavigation<ButtonOrder::cancel_first>;

} // namespace coretx::firmware
