// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/core/input_setup.hpp"
#include "coretx/radio/roboremo.hpp"
#include "coretx/ui/translation.hpp"

namespace coretx::firmware {

template <typename Transport> class BluetoothControl {
  public:
    constexpr void configure(const InputSetup &setup, const TimestampUs now) noexcept {
        if ((enabled_ == setup.bluetooth) && (baud_ == setup.bluetooth_baud)) {
            return;
        }
        stop();
        enabled_ = setup.bluetooth;
        baud_ = setup.bluetooth_baud;
        failed_ = false;
        if (enabled_) {
            start(now);
        }
    }

    constexpr void stop() noexcept {
        uart_.stop();
        protocol_.reset();
        pending_size_ = 0;
        reset_feedback();
        enabled_ = false;
    }

    constexpr void model_changed(const TimestampUs now) noexcept {
        const bool restart = enabled_ && !failed_;
        uart_.stop();
        protocol_.reset();
        pending_size_ = 0;
        reset_feedback();
        if (restart) {
            start(now);
        }
    }

    constexpr void service(const TimestampUs now, multiswitch::Pages &pages, const bool operable,
                           const std::uint32_t analog_available = 0) noexcept {
        if (!enabled_ || failed_) {
            return;
        }
        protocol_.service(now);
        protocol_.configure(analog_available);
        if (!operable) {
            protocol_.suspend();
        }
        if (!uart_.service(now)) {
            fail();
            return;
        }
        if (pending_size_ != 0) {
            if (!uart_.write(std::span{pending_reply_}.first(pending_size_))) {
                return;
            }
            pending_size_ = 0;
        }
        std::uint8_t byte{};
        for (unsigned budget{0}; budget < 32; ++budget) {
            if (!uart_.read(byte)) {
                break;
            }
            if (const auto response = protocol_.receive(byte, now, pages, operable);
                !response.empty()) {
                std::copy(response.begin(), response.end(), pending_reply_.begin());
                if (!uart_.write(std::span{pending_reply_}.first(response.size()))) {
                    pending_size_ = static_cast<std::uint8_t>(response.size());
                    break;
                }
            }
        }
    }

    constexpr void publish(const TimestampUs now, const multiswitch::Pages &pages,
                           const std::uint32_t analog_available) noexcept {
        if (!enabled_ || failed_) {
            return;
        }
        const auto state = pages.states() & pages.available();
        dirty_switches_ |= (state ^ observed_switches_) | (pages.available() ^ observed_available_);
        observed_switches_ = state;
        observed_available_ = pages.available();
        std::uint16_t available{};
        for (std::size_t i{0}; i < bluetooth_analog_count; ++i) {
            const auto bit = static_cast<std::uint16_t>(1U << i);
            if ((analog_available & (std::uint32_t{1} << bluetooth_analog_source(i))) != 0) {
                available |= bit;
                if (observed_analogs_[i] != protocol_.analogs()[i]) {
                    dirty_analogs_ |= bit;
                }
            }
        }
        dirty_analogs_ |= static_cast<std::uint16_t>(available ^ observed_analog_available_);
        observed_analog_available_ = available;
        observed_analogs_ = protocol_.analogs();
        if (protocol_.take_sync() || full_sync_) {
            dirty_switches_ = 0xFFFFFFFFU;
            dirty_analogs_ |= available;
            full_sync_ = false;
        }
        if ((pending_size_ != 0) || ((now - feedback_at_) < feedback_interval)) {
            return;
        }
        constexpr auto fields = 32 + bluetooth_analog_count;
        for (std::size_t offset{0}; offset < fields; ++offset) {
            const auto index = (next_feedback_ + offset) % fields;
            const bool analog = index >= 32;
            const auto slot = analog ? index - 32 : index;
            const auto bit = std::uint32_t{1} << slot;
            if (((analog ? dirty_analogs_ : dirty_switches_) & bit) == 0) {
                continue;
            }
            std::array<std::uint8_t, 16> bytes{};
            std::size_t size{};
            if (!analog) {
                bytes[0] = 'M';
                bytes[1] = static_cast<std::uint8_t>('1' + slot / 8);
                bytes[2] = static_cast<std::uint8_t>('1' + slot % 8);
                bytes[3] = ' ';
                bytes[4] = (state & bit) != 0 ? '1' : '0';
                bytes[5] = '\n';
                size = 6;
            } else {
                bytes[size++] = 'V';
                bytes[size++] = 'R';
                bytes[size++] = static_cast<std::uint8_t>('C' + slot);
                bytes[size++] = ' ';
                const auto value = (available & bit) != 0 ? protocol_.analogs()[slot] : 0;
                if (value < 0) {
                    bytes[size++] = '-';
                }
                auto magnitude = static_cast<unsigned>(value < 0 ? -value : value);
                const auto first = size;
                do {
                    bytes[size++] = static_cast<std::uint8_t>('0' + magnitude % 10);
                    magnitude /= 10;
                } while (magnitude != 0);
                std::reverse(bytes.begin() + static_cast<std::ptrdiff_t>(first),
                             bytes.begin() + static_cast<std::ptrdiff_t>(size));
                bytes[size++] = '\n';
            }
            if (!uart_.write(std::span{bytes}.first(size))) {
                return;
            }
            if (analog) {
                dirty_analogs_ &= static_cast<std::uint16_t>(~bit);
            } else {
                dirty_switches_ &= ~bit;
            }
            next_feedback_ = static_cast<std::uint8_t>((index + 1) % fields);
            feedback_at_ = now;
            return;
        }
    }

    [[nodiscard]] constexpr std::uint32_t held() const noexcept { return protocol_.held(); }
    [[nodiscard]] constexpr const BluetoothAnalogs &analogs() const noexcept {
        return protocol_.analogs();
    }
    constexpr void release(const std::uint32_t mask) noexcept { protocol_.release(mask); }
    [[nodiscard]] constexpr const char *message() const noexcept {
        return failed_ ? coretx::ui::tr::bluetooth_error : nullptr;
    }

  private:
    constexpr void start(const TimestampUs now) noexcept {
        feedback_at_ = now - feedback_interval;
        if (!uart_.initialize(bluetooth_baudrates[baud_], now)) {
            fail();
        }
    }
    constexpr void fail() noexcept {
        uart_.stop();
        protocol_.reset();
        pending_size_ = 0;
        failed_ = true;
    }
    constexpr void reset_feedback() noexcept {
        dirty_switches_ = observed_switches_ = observed_available_ = 0;
        dirty_analogs_ = observed_analog_available_ = 0;
        observed_analogs_.fill(0);
        next_feedback_ = 0;
        full_sync_ = true;
    }

    inline static constexpr DurationUs feedback_interval{20'000};
    Transport uart_{};
    bluetooth::RoboRemo protocol_{};
    BluetoothAnalogs observed_analogs_{};
    std::array<std::uint8_t, 16> pending_reply_{};
    std::uint32_t dirty_switches_{}, observed_switches_{}, observed_available_{};
    std::uint16_t dirty_analogs_{}, observed_analog_available_{};
    TimestampUs feedback_at_{};
    std::uint8_t pending_size_{}, next_feedback_{};
    std::uint8_t baud_{};
    bool enabled_{};
    bool failed_{};
    bool full_sync_{true};
};

} // namespace coretx::firmware
