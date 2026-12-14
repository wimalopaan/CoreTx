// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/ui/ui.hpp"
#include "coretx/utility/time.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace coretx::firmware {

using coretx::literals::operator""_us;

// After a 1.5 s hold the radio shuts down: a falling three-tone signal plays and the screen
// collapses like a CRT (to a line, then to a dot) before the supply latch is released.
class PowerButton {
  public:
    struct Tone {
        std::uint16_t hz{};
        DurationUs duration{};
    };
    inline static constexpr DurationUs startup_hold_duration{3'000'000};
    inline static constexpr DurationUs hold_duration{1'500'000};
    inline static constexpr DurationUs tone_step{130'000};
    inline static constexpr std::array<std::uint16_t, 3> farewell{1'760, 1'320, 880};
    inline static constexpr DurationUs collapse_vertical{450'000};
    inline static constexpr DurationUs collapse_horizontal{250'000};
    inline static constexpr DurationUs animation_duration{800'000};
    [[nodiscard]] constexpr bool update(const TimestampUs now, const bool pressed) noexcept {
        switch (state_) {
        case State::boot:
            if (!pressed) {
                since_ = now;
                state_ = State::release;
            }
            break;
        case State::release:
            if (pressed) {
                state_ = State::boot;
            } else if ((now - since_) >= 30'000_us) {
                state_ = State::ready;
            }
            break;
        case State::ready:
            if (pressed) {
                since_ = now;
                state_ = State::held;
            }
            break;
        case State::held:
            if (!pressed) {
                state_ = State::ready;
            } else if ((now - since_) >= hold_duration) {
                state_ = State::requested;
                since_ = now;
                tones_ = 0;
                return true;
            }
            break;
        case State::requested:
            break;
        }
        return false;
    }
    [[nodiscard]] constexpr bool requested() const noexcept { return state_ == State::requested; }
    // Time since the shutdown request; meaningful only while requested().
    [[nodiscard]] constexpr DurationUs elapsed(const TimestampUs now) const noexcept {
        return now - since_;
    }
    [[nodiscard]] constexpr bool animation_done(const TimestampUs now) const noexcept {
        return requested() && (elapsed(now) >= animation_duration);
    }
    // Returns each farewell tone once when it is due.
    [[nodiscard]] constexpr Tone next_tone(const TimestampUs now) noexcept {
        if (!requested() || (tones_ >= farewell.size()) ||
            (elapsed(now) < DurationUs{tones_ * tone_step.count()})) {
            return {};
        }
        return {farewell[tones_++], DurationUs{100'000}};
    }
    // Shutdown animation: a full-screen block collapses to a centre line, then to a dot.
    constexpr void render(coretx::ui::Framebuffer& display, const TimestampUs now) const noexcept {
        constexpr auto vertical = collapse_vertical.count();
        constexpr auto horizontal = collapse_horizontal.count();
        const auto t = elapsed(now).count();
        const auto [width, height] = [t] {
            if (t < vertical) {
                return std::pair{ui::Framebuffer::width,
                                 std::max(2, static_cast<int>(64U - (62U * t) / vertical))};
            }
            if (t < (vertical + horizontal)) {
                return std::pair{
                    std::max(2, static_cast<int>(ui::Framebuffer::width -
                        ((ui::Framebuffer::width - 2U) * (t - vertical)) / horizontal)), 2};
            }
            return std::pair{2, 2};
        }();
        display.rectangle((ui::Framebuffer::width - width) / 2, (64 - height) / 2, width, height);
    }

  private:
    enum class State : std::uint8_t { boot, release, ready, held, requested };
    TimestampUs since_{};
    State state_{};
    std::uint8_t tones_{};
};

} // namespace coretx::firmware
