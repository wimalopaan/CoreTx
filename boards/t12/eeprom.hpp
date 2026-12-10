// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/model_format.hpp"
#include "boards/t12/hardware.hpp"
#include "platform/stm32f072/i2c.hpp"

#include <span>

namespace coretx::t12 {

template <typename Io> struct EepromBus {
    using Error = firmware::I2cError;

    static void initialize() noexcept {
        using namespace stm32f2;
        output<Io>(wp_, true);
        for (const auto pin : {scl_, sda_}) {
            drive<Io>(pin, true);
            modify<Io>(gpio(pin) + 4U, 0, 1U << pin.number);
            modify<Io>(gpio(pin) + 0xCU, 3U << (pin.number * 2U), 0);
            mode<Io>(pin, 1);
        }
    }

    static void protect(const bool enabled) noexcept { stm32f2::drive<Io>(wp_, enabled); }
    static std::uint32_t now_us() noexcept { return Io::now_us(); }

    static Error start() noexcept {
        using namespace stm32f2;
        drive<Io>(sda_, true);
        if (!clock_high()) {
            return Error::timeout;
        }
        if (!level<Io>(sda_)) {
            return Error::busy;
        }
        drive<Io>(sda_, false);
        Io::delay_us(5);
        drive<Io>(scl_, false);
        return Error::none;
    }

    static Error stop() noexcept {
        using namespace stm32f2;
        drive<Io>(scl_, false);
        drive<Io>(sda_, false);
        const bool clock = clock_high();
        drive<Io>(sda_, true);
        Io::delay_us(5);
        return clock ? Error::none : Error::timeout;
    }

    static Error send(std::uint8_t byte) noexcept {
        bool high{};
        for (unsigned i = 0; i < 8; ++i, byte <<= 1U) {
            if (!bit((byte & 0x80U) != 0, high)) {
                return Error::timeout;
            }
        }
        if (!bit(true, high)) {
            return Error::timeout;
        }
        return high ? Error::nack : Error::none;
    }

    static Error receive(std::uint8_t& byte, const bool ack) noexcept {
        byte = 0;
        bool high{};
        for (unsigned i = 0; i < 8; ++i) {
            if (!bit(true, high)) {
                return Error::timeout;
            }
            byte = static_cast<std::uint8_t>((byte << 1U) | high);
        }
        return bit(!ack, high) ? Error::none : Error::timeout;
    }

  private:
    // OpenTX's T12 assignment, operated as a single-master, open-drain standard-mode bus.
    inline static constexpr Pin scl_{b, 6}, sda_{b, 7}, wp_{b, 9};

    static bool clock_high() noexcept {
        using namespace stm32f2;
        Io::delay_us(5);
        drive<Io>(scl_, true);
        const auto started = now_us();
        while (!level<Io>(scl_)) {
            if (now_us() - started >= 100U) {
                return false;
            }
        }
        Io::delay_us(5);
        return true;
    }

    static bool bit(const bool released, bool& high) noexcept {
        using namespace stm32f2;
        drive<Io>(sda_, released);
        if (!clock_high()) {
            return false;
        }
        high = level<Io>(sda_);
        drive<Io>(scl_, false);
        return true;
    }
};

template <typename Bus> struct Eeprom {
    using Error = firmware::I2cError;
    using State = firmware::StorageProbeState;
    inline static constexpr std::size_t capacity = 32'768;
    inline static constexpr std::size_t page_size = 64;
    static_assert(firmware::models::memory_size <= capacity);

    static void initialize() noexcept {
        Bus::initialize();
        state_ = State::scanning;
        error_ = Error::none;
        pending_ = false;
    }

    static void probe() noexcept {
        if (state_ != State::scanning) {
            return;
        }
        error_ = poll();
        state_ = error_ == Error::none   ? State::found
                 : error_ == Error::nack ? State::not_found
                                         : State::failed;
    }
    static State state() noexcept { return state_; }
    static firmware::StorageProbeResult result() noexcept {
        return {state_, error_, acknowledged()};
    }
    static std::uint8_t acknowledged() noexcept {
        return state_ == State::found
                   ? 1U << (device_ - firmware::StorageProbeResult::first_address)
                   : 0;
    }
    static bool unavailable_since_startup() noexcept {
        return state_ == State::not_found || state_ == State::failed;
    }
    static void select(std::uint8_t) noexcept {} // The board has one fixed EEPROM address.
    static bool busy() noexcept { return pending_; }
    static Error error() noexcept { return error_; }

    static bool read(const std::uint16_t address, const std::span<std::uint8_t> data) noexcept {
        if (!valid(address, data.size())) {
            return false;
        }
        if ((error_ = Bus::start()) != Error::none) {
            return false;
        }
        error_ = memory_address(address);
        if (error_ == Error::none) {
            error_ = Bus::start();
        }
        if (error_ == Error::none) {
            error_ = Bus::send((device_ << 1U) | 1U);
        }
        for (std::size_t i = 0; i < data.size() && error_ == Error::none; ++i) {
            error_ = Bus::receive(data[i], i + 1U < data.size());
        }
        error_ = stop(error_);
        return error_ == Error::none;
    }

    static bool write(const std::uint16_t address,
                      const std::span<const std::uint8_t> data) noexcept {
        if (!valid(address, data.size())) {
            return false;
        }
        Bus::protect(false);
        if ((error_ = Bus::start()) == Error::none) {
            error_ = memory_address(address);
            for (const auto byte : data) {
                if (error_ != Error::none) {
                    break;
                }
                error_ = Bus::send(byte);
            }
            error_ = stop(error_);
        }
        if (error_ != Error::none) {
            Bus::protect(true);
            return false;
        }
        pending_ = true;
        started_ = polled_ = Bus::now_us();
        return true;
    }

    static void service(TimestampUs) noexcept {
        if (!pending_) {
            return;
        }
        const auto now = Bus::now_us();
        if (now - polled_ < 500U) {
            return;
        }
        polled_ = now;
        error_ = poll();
        if (error_ == Error::nack) {
            if (now - started_ < 15'000U) {
                error_ = Error::none;
                return;
            }
            error_ = Error::timeout;
        }
        pending_ = false;
        Bus::protect(true);
    }

  private:
    inline static constexpr std::uint8_t device_ = 0x51;
    inline static State state_{};
    inline static Error error_{};
    inline static bool pending_{};
    inline static std::uint32_t started_{}, polled_{};

    static bool valid(const std::size_t address, const std::size_t count) noexcept {
        if (pending_ || state_ != State::found || address >= capacity || count == 0 ||
            count > page_size - address % page_size) {
            error_ = pending_ ? Error::busy : Error::invalid_request;
            return false;
        }
        return true;
    }

    static Error memory_address(const std::uint16_t address) noexcept {
        if (const auto result = Bus::send(device_ << 1U); result != Error::none) {
            return result;
        }
        if (const auto result = Bus::send(static_cast<std::uint8_t>(address >> 8U));
            result != Error::none) {
            return result;
        }
        return Bus::send(static_cast<std::uint8_t>(address));
    }

    static Error stop(const Error result) noexcept {
        const auto stopped = Bus::stop();
        return stopped == Error::none ? result : stopped;
    }

    static Error poll() noexcept {
        if (const auto result = Bus::start(); result != Error::none) {
            return result;
        }
        return stop(Bus::send(device_ << 1U));
    }
};

template <typename Memory> struct EepromProbe : Memory {
    static void service(TimestampUs) noexcept { Memory::probe(); }
};

} // namespace coretx::t12
