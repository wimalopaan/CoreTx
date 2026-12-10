// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/core/input_setup.hpp"
#include "coretx/radio/multiswitch.hpp"

#include <string_view>

namespace coretx::bluetooth {

class RoboRemo {
  public:
    inline static constexpr DurationUs timeout{1'000'000};

    constexpr void reset() noexcept { *this = {}; }
    constexpr void release(const std::uint32_t mask = 0xFFFFFFFFU) noexcept { held_ &= ~mask; }
    constexpr void suspend() noexcept {
        held_ = 0;
        analogs_.fill(0);
    }
    constexpr void configure(const std::uint32_t available) noexcept {
        analog_available_ = available;
        for (std::size_t i = 0; i < analogs_.size(); ++i) {
            if ((available & (std::uint32_t{1} << bluetooth_analog_source(i))) == 0) {
                analogs_[i] = 0;
            }
        }
    }
    [[nodiscard]] constexpr std::uint32_t held() const noexcept { return held_; }
    [[nodiscard]] constexpr const BluetoothAnalogs &analogs() const noexcept { return analogs_; }
    [[nodiscard]] constexpr bool take_sync() noexcept {
        const bool sync = sync_;
        sync_ = false;
        return sync;
    }

    constexpr void service(const TimestampUs now) noexcept {
        if ((now - alive_at_) >= timeout) {
            suspend();
            connected_ = false;
        }
        if (((size_ != 0) || dropping_) && ((now - byte_at_) >= timeout)) {
            size_ = 0;
            dropping_ = true;
        }
    }

    // The returned view is valid until the next input byte.
    [[nodiscard]] constexpr std::string_view receive(const std::uint8_t byte, const TimestampUs now,
                                                     multiswitch::Pages &pages,
                                                     const bool operable) noexcept {
        service(now);
        byte_at_ = now;
        if (byte != '\n') {
            if (!dropping_) {
                if (size_ == line_.size()) {
                    dropping_ = true;
                } else {
                    line_[size_++] = static_cast<char>(byte);
                }
            }
            return {};
        }
        if (dropping_) {
            dropping_ = false;
            size_ = 0;
            return "ERR LINE\n";
        }
        auto size = size_;
        size_ = 0;
        if ((size != 0) && (line_[size - 1] == '\r')) {
            --size;
        }
        const std::string_view command{line_.data(), size};
        if (command == "alive") {
            touch(now);
            return "OK alive\n";
        }
        if (command == "sync") {
            touch(now);
            sync_ = true;
            return "OK sync\n";
        }
        if ((size >= 5) && (line_[0] == 'V') && (line_[1] == 'R') && (line_[2] >= 'C') &&
            (line_[2] <= 'M') && (line_[3] == ' ')) {
            std::size_t pos = 4;
            const bool negative = line_[pos] == '-';
            if (negative) {
                ++pos;
            }
            if (pos == size) {
                return "ERR COMMAND\n";
            }
            std::int32_t value{};
            for (; pos < size; ++pos) {
                if ((line_[pos] < '0') || (line_[pos] > '9')) {
                    return "ERR COMMAND\n";
                }
                value = value * 10 + (line_[pos] - '0');
                if (value > resolution) {
                    return "ERR VALUE\n";
                }
            }
            if (!operable) {
                return "ERR BUSY\n";
            }
            const auto index = static_cast<std::size_t>(line_[2] - 'C');
            if ((analog_available_ & (std::uint32_t{1} << bluetooth_analog_source(index))) == 0) {
                return "ERR UNAVAILABLE\n";
            }
            analogs_[index] = static_cast<std::int16_t>(negative ? -value : value);
            touch(now);
            analog_reply_[5] = line_[2];
            return {analog_reply_.data(), analog_reply_.size()};
        }
        if ((size != 5) || (line_[0] != 'M') || (line_[1] < '1') || (line_[1] > '4') ||
            (line_[2] < '1') || (line_[2] > '8') || (line_[3] != ' ') ||
            ((line_[4] != '0') && (line_[4] != '1'))) {
            return "ERR COMMAND\n";
        }
        if (!operable) {
            return "ERR BUSY\n";
        }
        const auto page = static_cast<std::size_t>(line_[1] - '1');
        const auto button = static_cast<std::size_t>(line_[2] - '1');
        const bool on = line_[4] == '1';
        const auto result = pages.set_manual(page, button, on);
        if (result == multiswitch::Pages::SetResult::unavailable) {
            return "ERR UNAVAILABLE\n";
        }
        if (result == multiswitch::Pages::SetResult::locked) {
            return "ERR LOCKED\n";
        }
        const auto bit = std::uint32_t{1} << (page * multiswitch::switch_count + button);
        if (result == multiswitch::Pages::SetResult::momentary) {
            if (on) {
                held_ |= bit;
            } else {
                held_ &= ~bit;
            }
        } else {
            held_ &= ~bit;
        }
        touch(now);
        reply_[4] = line_[1];
        reply_[5] = line_[2];
        return {reply_.data(), reply_.size()};
    }

  private:
    constexpr void touch(const TimestampUs now) noexcept {
        if (!connected_) {
            sync_ = true;
        }
        connected_ = true;
        alive_at_ = now;
    }
    std::array<char, 16> line_{};
    std::array<char, 7> reply_{'O', 'K', ' ', 'M', '1', '1', '\n'};
    TimestampUs alive_at_{};
    TimestampUs byte_at_{};
    std::uint32_t held_{};
    std::uint32_t analog_available_{};
    BluetoothAnalogs analogs_{};
    std::array<char, 7> analog_reply_{'O', 'K', ' ', 'V', 'R', 'C', '\n'};
    std::uint8_t size_{};
    bool dropping_{};
    bool connected_{}, sync_{};
};

} // namespace coretx::bluetooth
