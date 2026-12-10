// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/storage_probe.hpp"

#include <span>

namespace coretx::firmware {

template <typename Bus, std::uint8_t Address, std::size_t Capacity> struct Eeprom24xx {
    using Error = firmware::I2cError;
    using State = firmware::StorageProbeState;
    inline static constexpr std::size_t capacity = Capacity;
    inline static constexpr std::size_t page_size = 64;
    static_assert(Address >= StorageProbeResult::first_address &&
                  Address <= StorageProbeResult::last_address);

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
    inline static constexpr std::uint8_t device_ = Address;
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

template <typename Memory> struct FixedEepromProbe : Memory {
    static void service(TimestampUs) noexcept { Memory::probe(); }
};

} // namespace coretx::firmware
