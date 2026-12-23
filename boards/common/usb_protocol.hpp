// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/model_codec.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace coretx::firmware::usb {

inline constexpr std::size_t header_size = 6;
inline constexpr std::size_t max_payload = 34;
inline constexpr std::size_t frame_size = header_size + max_payload + 4;

enum class Command : std::uint8_t {
    none = 0,
    hello = 1,
    get = 2,
    put = 3,
    data = 4,
    commit = 5,
    abort = 6,
    device_info = 7,
    dfu_prepare = 8,
    dfu_reset = 9,
    live_open = 10,
    live_put = 11,
    live_apply = 12,
    live_save = 13,
    live_ping = 14,
    calibration_open = 15,
    calibration_poll = 16,
    calibration_start = 17,
    calibration_center = 18,
    calibration_save = 19,
    input_settings = 20,
    input_settings_save = 21,
    invalid = 255
};
inline constexpr auto transfer_info = static_cast<Command>(22);
inline constexpr auto bench_open = static_cast<Command>(23);
inline constexpr auto bench_status = static_cast<Command>(24);
inline constexpr auto bench_end = static_cast<Command>(25);
enum class Reply : std::uint8_t {
    ok = 0x80,
    info = 0x81,
    data = 0x82,
    end = 0x83,
    wait = 0x84,
    saved = 0x85,
    device_info = 0x86,
    live_applied = 0x87,
    calibration = 0x88,
    input_settings = 0x89,
    bench_status = 0x8a,
    error = 0xff
};
enum class Error : std::uint8_t {
    unavailable = 1,
    put,
    data,
    commit,
    busy,
    cancelled,
    timeout,
    import,
    storage,
    command,
    transfer
};

struct Request {
    Command command{Command::none};
    std::array<std::uint8_t, 32> data{};
    std::uint32_t checksum{};
    std::uint16_t offset{};
    std::uint8_t slot{};
    std::uint8_t size{};
};

[[nodiscard]] constexpr std::uint16_t word(const std::uint8_t* bytes) noexcept {
    return static_cast<std::uint16_t>(std::uint16_t{bytes[0]} | (std::uint16_t{bytes[1]} << 8U));
}
[[nodiscard]] constexpr std::uint32_t dword(const std::uint8_t* bytes) noexcept {
    return std::uint32_t{bytes[0]} | (std::uint32_t{bytes[1]} << 8U) |
           (std::uint32_t{bytes[2]} << 16U) | (std::uint32_t{bytes[3]} << 24U);
}
constexpr void put_word(std::uint8_t* bytes, const std::uint16_t value) noexcept {
    bytes[0] = static_cast<std::uint8_t>(value);
    bytes[1] = static_cast<std::uint8_t>(value >> 8U);
}
constexpr void put_dword(std::uint8_t* bytes, const std::uint32_t value) noexcept {
    for (unsigned i{0}; i < 4; ++i) {
        bytes[i] = static_cast<std::uint8_t>(value >> (8U * i));
    }
}
[[nodiscard]] constexpr std::size_t encode(const std::uint8_t type,
                                           const std::span<const std::uint8_t> payload,
                                           std::array<std::uint8_t, frame_size>& frame) noexcept {
    if (payload.size() > max_payload) {
        return 0;
    }
    frame[0] = 'C';
    frame[1] = 'T';
    frame[2] = 1;
    frame[3] = type;
    put_word(frame.data() + 4, static_cast<std::uint16_t>(payload.size()));
    for (std::size_t i{0}; i < payload.size(); ++i) {
        frame[header_size + i] = payload[i];
    }
    const auto size = header_size + payload.size() + 4;
    put_dword(frame.data() + size - 4, coretx::storage::crc32(std::span{frame}.first(size - 4)));
    return size;
}

class Parser {
  public:
    [[nodiscard]] constexpr Request receive(const std::uint8_t byte) noexcept {
        if (((size_ == 0) && (byte != 'C')) || ((size_ == 1) && (byte != 'T')) ||
            ((size_ == 2) && (byte != 1))) {
            reset();
            return {Command::invalid};
        }
        buffer_[size_++] = byte;
        if (size_ == header_size) {
            const auto payload = word(buffer_.data() + 4);
            if (payload > max_payload) {
                reset();
                return {Command::invalid};
            }
            expected_ = header_size + payload + 4;
        }
        if (size_ != expected_) {
            return {};
        }
        const auto valid = dword(buffer_.data() + expected_ - 4) ==
                           coretx::storage::crc32(std::span{buffer_}.first(expected_ - 4));
        const auto result = valid ? parse() : Request{Command::invalid};
        reset();
        return result;
    }

    constexpr void reset() noexcept {
        size_ = 0;
        expected_ = 0;
    }

  private:
    [[nodiscard]] constexpr Request parse() const noexcept {
        const auto command = static_cast<Command>(buffer_[3]);
        const auto length = word(buffer_.data() + 4);
        const auto* const payload = buffer_.data() + header_size;
        if (((command == Command::hello) || (command == Command::commit) ||
             (command == Command::abort) || (command == Command::device_info) ||
             (command == Command::dfu_prepare) || (command == Command::dfu_reset) ||
             (command == Command::live_open) || (command == Command::live_apply) ||
             (command == Command::live_save) || (command == Command::live_ping) ||
             (!features::i6_uart_transfer && command == transfer_info) ||
             (features::usb_live_model &&
              (command == bench_open || command == bench_status || command == bench_end)) ||
             (command >= Command::calibration_open && command <= Command::input_settings)) &&
            (length == 0)) {
            return {command};
        }
        if ((command == Command::get) && (length == 1) && (payload[0] < models::count)) {
            return {command, {}, 0, 0, payload[0]};
        }
        if (command == Command::input_settings_save && length >= 3 && length <= 5) {
            Request result{command};
            std::copy_n(payload, length, result.data.begin());
            result.size = static_cast<std::uint8_t>(length);
            return result;
        }
        if (((command == Command::put) || (command == Command::live_put)) &&
            (length == 7) && (payload[0] < models::count) &&
            (word(payload + 1) == models::record_size)) {
            return {command, {}, dword(payload + 3), 0, payload[0]};
        }
        if ((command == Command::data) && (length >= 3) && (length <= max_payload)) {
            Request result{command};
            result.offset = word(payload);
            result.size = static_cast<std::uint8_t>(length - 2);
            if (result.offset + result.size > models::record_size) {
                return {Command::invalid};
            }
            for (std::size_t i{0}; i < result.size; ++i) {
                result.data[i] = payload[i + 2];
            }
            return result;
        }
        return {Command::invalid};
    }
    std::array<std::uint8_t, frame_size> buffer_{};
    std::size_t size_{};
    std::size_t expected_{};
};

class Upload {
  public:
    [[nodiscard]] constexpr bool begin(const Request& request, models::Record& record) noexcept {
        if (((request.command != Command::put) && (request.command != Command::live_put)) ||
            (request.slot >= models::count) || active_) {
            return false;
        }
        record_ = &record;
        slot_ = request.slot;
        checksum_ = request.checksum;
        received_ = 0;
        active_ = true;
        complete_ = false;
        return true;
    }
    [[nodiscard]] constexpr bool append(const Request& request) noexcept {
        if (!active_ || complete_ || (request.command != Command::data) ||
            (request.offset != received_) || (request.size == 0) ||
            (request.size > request.data.size()) || (received_ + request.size > record_->size())) {
            return false;
        }
        for (std::size_t i{0}; i < request.size; ++i) {
            (*record_)[received_ + i] = request.data[i];
        }
        received_ += request.size;
        return true;
    }
    [[nodiscard]] constexpr bool finish() noexcept {
        if (!active_ || complete_ || (received_ != record_->size()) ||
            (coretx::storage::crc32(*record_) != checksum_)) {
            return false;
        }
        complete_ = true;
        return true;
    }
    constexpr void abort() noexcept {
        active_ = false;
        complete_ = false;
        received_ = 0;
        record_ = nullptr;
    }
    [[nodiscard]] constexpr const models::Record* record() const noexcept {
        return complete_ ? record_ : nullptr;
    }
    [[nodiscard]] constexpr std::uint8_t slot() const noexcept { return slot_; }

  private:
    models::Record* record_{};
    std::uint32_t checksum_{};
    std::size_t received_{};
    std::uint8_t slot_{};
    bool active_{};
    bool complete_{};
};
} // namespace coretx::firmware::usb
