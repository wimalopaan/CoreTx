// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace coretx::firmware::raw_serial {

inline constexpr std::uint32_t baud_rate = 300;

// Main-loop access must exclude the sampling interrupt.
class Uart {
  public:
    static constexpr unsigned samples_per_bit = 8;

    [[nodiscard]] bool tick(const bool rx) noexcept {
        receive(rx);
        if ((tx_ticks_ != 0) && (--tx_ticks_ != 0))
            return tx_level_;
        if (tx_bits_ == 0) {
            std::uint8_t byte{};
            if (!tx_.pop(byte))
                return tx_level_ = true;
            tx_word_ = static_cast<std::uint16_t>(0x200U | (unsigned{byte} << 1U));
            tx_bits_ = 10;
        }
        tx_level_ = (tx_word_ & 1U) != 0;
        tx_word_ >>= 1U;
        --tx_bits_;
        tx_ticks_ = samples_per_bit;
        return tx_level_;
    }

    [[nodiscard]] std::size_t read(const std::span<std::uint8_t> bytes) noexcept {
        std::size_t count{};
        while ((count < bytes.size()) && rx_.pop(bytes[count]))
            ++count;
        return count;
    }
    [[nodiscard]] std::size_t write(const std::span<const std::uint8_t> bytes) noexcept {
        std::size_t count{};
        while ((count < bytes.size()) && tx_.push(bytes[count]))
            ++count;
        return count;
    }
    [[nodiscard]] bool take_error() noexcept {
        if (!error_)
            return false;
        rx_ = {};
        error_ = false;
        return true;
    }

  private:
    struct Queue {
        std::array<std::uint8_t, 64> bytes{};
        unsigned head{}, tail{};

        [[nodiscard]] bool push(const std::uint8_t byte) noexcept {
            const auto next = (head + 1U) % bytes.size();
            if (next == tail)
                return false;
            bytes[head] = byte;
            head = static_cast<unsigned>(next);
            return true;
        }
        [[nodiscard]] bool pop(std::uint8_t &byte) noexcept {
            if (head == tail)
                return false;
            byte = bytes[tail];
            tail = (tail + 1U) % static_cast<unsigned>(bytes.size());
            return true;
        }
    };
    enum class RxState : std::uint8_t { idle, start, data, stop, recover };

    void receive(const bool level) noexcept {
        if (error_)
            return;
        switch (rx_state_) {
        case RxState::recover:
            if (level)
                rx_state_ = RxState::idle;
            break;
        case RxState::idle:
            if (!level) {
                rx_state_ = RxState::start;
                rx_ticks_ = samples_per_bit / 2;
            }
            break;
        case RxState::start:
            if (--rx_ticks_ == 0) {
                rx_state_ = level ? RxState::idle : RxState::data;
                rx_ticks_ = samples_per_bit;
                rx_bits_ = rx_byte_ = 0;
            }
            break;
        case RxState::data:
            if (--rx_ticks_ == 0) {
                if (level)
                    rx_byte_ |= static_cast<std::uint8_t>(1U << rx_bits_);
                if (++rx_bits_ == 8)
                    rx_state_ = RxState::stop;
                rx_ticks_ = samples_per_bit;
            }
            break;
        case RxState::stop:
            if (--rx_ticks_ == 0) {
                error_ = !level || !rx_.push(rx_byte_);
                rx_state_ = error_ ? RxState::recover : RxState::idle;
            }
            break;
        }
    }

    Queue rx_{}, tx_{};
    RxState rx_state_{RxState::recover};
    unsigned rx_ticks_{}, rx_bits_{}, tx_ticks_{}, tx_bits_{};
    std::uint16_t tx_word_{};
    std::uint8_t rx_byte_{};
    bool tx_level_{true}, error_{};
};

[[nodiscard]] bool initialize() noexcept;
inline void service() noexcept {}

struct Link {
    // Unlike CDC, a three-wire UART has no host-presence signal.
    [[nodiscard]] static bool connected() noexcept { return true; }
    [[nodiscard]] static bool take_error() noexcept;
    [[nodiscard]] static std::size_t read(std::uint8_t *bytes, std::size_t size) noexcept;
    [[nodiscard]] static std::size_t write(const std::uint8_t *bytes, std::size_t size) noexcept;
};

} // namespace coretx::firmware::raw_serial
