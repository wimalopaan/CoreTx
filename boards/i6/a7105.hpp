// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/i6/hardware.hpp"
#include "platform/stm32f072/afhds2a.hpp"

namespace coretx::i6 {

template <typename Io> struct A7105 {
    using enum firmware::A7105FrontEnd;
    using Error = firmware::A7105Error;
    using State = firmware::A7105State;
    static void initialize(const TimestampUs now) noexcept {
        using namespace firmware::a7105;
        power_off();
        kl16::output<Io>(sck, false);
        kl16::input<Io>(data);
        info_ = {State::starting, Error::none};
        const std::uint8_t reset_value = reset;
        exchange(mode, {&reset_value, 1}, {});
        started_ = now;
    }

    static void service(const TimestampUs now) noexcept {
        using namespace firmware::a7105;
        if (info_.state != State::starting || (now - started_) < settling_time) {
            return;
        }
        info_.signature = read_register(pll_ii);
        if (info_.signature != signature) {
            fail(Error::signature);
            return;
        }
        const auto original = read_register(pll_i);
        const auto probe = static_cast<std::uint8_t>(original ^ probe_mask);
        exchange(pll_i, {&probe, 1}, {});
        const auto tested = read_register(pll_i);
        exchange(pll_i, {&original, 1}, {});
        if (tested != probe || read_register(pll_i) != original) {
            fail(Error::verify);
            return;
        }
        exchange(standby, {}, {});
        info_.state = State::ready;
    }

    static void power_off() noexcept {
        front_end(off);
        kl16::drive<Io>(rf_select, true);
        info_.state = State::off;
        count_ = 0;
    }
    static void front_end(const firmware::A7105FrontEnd state) noexcept {
        kl16::drive<Io>(rf_disable[0], true);
        kl16::drive<Io>(rf_disable[1], true);
        if (state != off) {
            kl16::drive<Io>(rf_disable[state == transmit ? 0 : 1], false);
        }
        info_.front_end = state;
    }
    static bool command(const std::uint8_t command, const std::span<const std::uint8_t> bytes,
                        const std::uint8_t count, TimestampUs) noexcept {
        if (info_.state != State::ready || bytes.size() > afhds2a::tx_size ||
            count > incoming_.size() || (count != 0 && !bytes.empty())) {
            fail(Error::sequence);
            return false;
        }
        count_ = count;
        exchange(command, bytes, payload_storage());
        return true;
    }
    static constexpr bool busy() noexcept { return false; }
    static bool completed() noexcept { return info_.state == State::ready; }
    static firmware::A7105Info info() noexcept { return info_; }
    static std::uint8_t value() noexcept { return incoming_[0]; }
    static std::span<const std::uint8_t> payload() noexcept { return payload_storage(); }

  private:
    static constexpr Pin sck{Port::c, 5};
    static constexpr Pin data{Port::c, 6};

    static void exchange(const std::uint8_t command, const std::span<const std::uint8_t> bytes,
                         const std::span<std::uint8_t> incoming) noexcept {
        // The stock board shares one SDIO wire. Release it before clocking the response.
        kl16::output<Io>(data, false);
        kl16::drive<Io>(rf_select, false);
        write_byte(command);
        for (const auto byte : bytes) {
            write_byte(byte);
        }
        kl16::input<Io>(data);
        for (auto& byte : incoming) {
            unsigned bits{};
            for (unsigned i{}; i < 8; ++i) {
                kl16::drive<Io>(sck, true);
                bits = (bits << 1U) | static_cast<unsigned>(kl16::level<Io>(data));
                kl16::drive<Io>(sck, false);
            }
            byte = static_cast<std::uint8_t>(bits);
        }
        kl16::drive<Io>(rf_select, true);
    }
    static void write_byte(const std::uint8_t byte) noexcept {
        for (unsigned bit{128}; bit != 0; bit >>= 1U) {
            kl16::drive<Io>(data, (byte & bit) != 0);
            kl16::drive<Io>(sck, true);
            kl16::drive<Io>(sck, false);
        }
    }
    static std::uint8_t read_register(const std::uint8_t address) noexcept {
        std::uint8_t result{};
        exchange(firmware::a7105::read | address, {}, {&result, 1});
        return result;
    }
    static void fail(const Error error) noexcept {
        power_off();
        info_.state = State::failed;
        info_.error = error;
    }
    static std::span<std::uint8_t> payload_storage() noexcept {
        return {incoming_.data(), count_};
    }
    inline static std::array<std::uint8_t, afhds2a::rx_size> incoming_{};
    inline static firmware::A7105Info info_{State::off, Error::none};
    inline static TimestampUs started_{};
    inline static std::uint8_t count_{};
};

} // namespace coretx::i6
