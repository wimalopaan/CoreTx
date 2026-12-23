// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/radio/crsf.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>

namespace coretx::firmware {

enum class ElrsBindTarget : std::uint8_t { tx, rx, both };
enum class ElrsBindStatus : std::uint8_t {
    idle, sending, sent, confirmed, timeout, cancelled, rejected, unavailable
};

class ElrsBindTransport {
  public:
    using Endpoint = const void*; // Address of the transport's stable config() object.
    using Target = ElrsBindTarget;
    using Status = ElrsBindStatus;
    using Uid = std::array<std::uint8_t, 6>;
    inline static constexpr std::size_t phrase_max = 52;

    static bool parse_uid(std::string_view text, Uid& uid) noexcept {
        Uid bytes{};
        unsigned count{};
        while (!text.empty() && count < bytes.size()) {
            const auto separator = text.find(',');
            auto part = text.substr(0, separator);
            while (!part.empty() && part.front() == ' ') part.remove_prefix(1);
            while (!part.empty() && part.back() == ' ') part.remove_suffix(1);
            if (part.empty() || part.size() > 3) return false;
            unsigned value{};
            for (const auto ch : part) {
                if (ch < '0' || ch > '9') return false;
                value = value * 10U + static_cast<unsigned>(ch - '0');
            }
            if (value > 255) return false;
            bytes[count++] = static_cast<std::uint8_t>(value);
            if (separator == std::string_view::npos) {
                if (count < 4) return false;
                uid = {};
                std::copy_n(bytes.begin(), count, uid.end() - static_cast<std::ptrdiff_t>(count));
                return true;
            }
            text.remove_prefix(separator + 1);
        }
        return false;
    }

    [[nodiscard]] bool busy() const noexcept { return phase_ != Phase::idle; }
    [[nodiscard]] Status status() const noexcept { return status_; }
    [[nodiscard]] Status status(Target target) const noexcept {
        return target == Target::both ? status_ : result(target).status;
    }
    [[nodiscard]] std::optional<Uid> uid(Target target) const noexcept {
        return target == Target::both ? std::nullopt : result(target).uid;
    }
    [[nodiscard]] bool starting_receiver_operation() const noexcept {
        return device_ == Target::rx &&
               (phase_ == Phase::send ||
                (phase_ == Phase::request && operation_ == Operation::read && !requested_));
    }
    // Retained until the next operation, even when readback fails or the operation is cancelled.
    [[nodiscard]] bool write_transmitted() const noexcept {
        return write_transmitted(Target::both);
    }
    [[nodiscard]] bool write_transmitted(Target target) const noexcept {
        return target == Target::both ? results_[0].written || results_[1].written
                                      : result(target).written;
    }

    [[nodiscard]] bool bind_tx(Endpoint endpoint) noexcept {
        return start(endpoint, Target::tx, Operation::bind);
    }
    [[nodiscard]] bool read_uid(Endpoint endpoint, Target target) noexcept {
        return start(endpoint, target, Operation::read);
    }
    [[nodiscard]] bool write_uid(Endpoint endpoint, Target target, const Uid& uid) noexcept {
        if (!start(endpoint, target, Operation::write_uid)) return false;
        data_size_ = static_cast<std::uint8_t>(uid.size());
        std::copy(uid.begin(), uid.end(), data_.begin());
        return true;
    }
    [[nodiscard]] bool write_phrase(Endpoint endpoint, Target target,
                                    std::string_view phrase) noexcept {
        if (phrase.empty() || phrase.size() > phrase_max || phrase.find('\0') != phrase.npos) {
            return false;
        }
        if (!start(endpoint, target, Operation::write_phrase)) return false;
        data_size_ = static_cast<std::uint8_t>(phrase.size());
        for (std::size_t i = 0; i < phrase.size(); ++i) {
            data_[i] = static_cast<std::uint8_t>(phrase[i]);
        }
        return true;
    }
    void cancel() noexcept { abort(Status::cancelled); }
    void transport_lost(Endpoint endpoint) noexcept {
        if (matches(endpoint)) abort(Status::unavailable);
    }

    void service(TimestampUs now) noexcept {
        if (!busy()) return;
        if (!timed_) {
            started_ = now;
            timed_ = true;
        }
        switch (phase_) {
        case Phase::idle:
            break;
        case Phase::send:
            if (now - started_ >= retry_window) abort(Status::timeout);
            break;
        case Phase::settle:
            if (now - last_sent_ >= settle_time) {
                if (target_ == Target::both && device_ == Target::rx) {
                    queue(Target::tx, Phase::send, now);
                } else {
                    queue(device_, Phase::request, now);
                }
            }
            break;
        case Phase::request:
        case Phase::response:
            if (now - started_ >= retry_window) {
                complete_read(now, result(device_).uid ? Status::rejected : Status::timeout);
            } else if (phase_ == Phase::response && now - last_sent_ >= retry_interval) {
                phase_ = Phase::request;
            }
            break;
        }
    }

    [[nodiscard]] std::size_t next_frame_size(Endpoint endpoint) const noexcept {
        if (!matches(endpoint)) return 0;
        if (phase_ == Phase::request) return 10;
        if (phase_ != Phase::send) return 0;
        return operation_ == Operation::bind ? 9 : 10 + data_size_;
    }
    [[nodiscard]] std::size_t prepare_frame(Endpoint endpoint,
                                            std::span<std::uint8_t> frame) const noexcept {
        const auto size = next_frame_size(endpoint);
        if (size == 0 || frame.size() < size) return 0;
        frame[0] = crsf::CRSF_ADDRESS_CRSF_TRANSMITTER;
        frame[1] = static_cast<std::uint8_t>(size - 2);
        frame[3] = address(device_);
        frame[4] = crsf::CRSF_ADDRESS_RADIO_TRANSMITTER;
        if (operation_ == Operation::bind) {
            frame[2] = crsf::CRSF_FRAMETYPE_COMMAND;
            frame[5] = crsf::CRSF_COMMAND_SUBCMD_RX;
            frame[6] = crsf::CRSF_COMMAND_SUBCMD_RX_BIND;
            frame[7] = command_crc(frame.subspan(2, 5));
        } else {
            const bool read = phase_ == Phase::request;
            frame[2] = read ? crsf::CRSF_FRAMETYPE_MSP_REQ : crsf::CRSF_FRAMETYPE_MSP_WRITE;
            frame[5] = msp_v1_start;
            frame[6] = read ? 1 : static_cast<std::uint8_t>(1 + data_size_);
            frame[7] = rxtx_config;
            frame[8] = (!read && operation_ == Operation::write_phrase) ? bind_phrase : uid_subcmd;
            if (!read) std::copy_n(data_.begin(), data_size_, frame.begin() + 9);
        }
        frame[size - 1] = crsf::crc8(frame.subspan(2, size - 3));
        return size;
    }
    // Commit only after the RF driver accepts the frame for transmission.
    void frame_sent(Endpoint endpoint, TimestampUs now) noexcept {
        if (!next_frame_size(endpoint)) return;
        last_sent_ = now;
        if (phase_ == Phase::request) {
            requested_ = true;
            phase_ = Phase::response;
            return;
        }
        result(device_).status = Status::sent;
        if (operation_ == Operation::bind) {
            finish(Status::sent);
        } else {
            result(device_).written = true;
            phase_ = Phase::settle;
        }
    }

    // Called only with CRC-checked frames from the selected link's CRSF stream.
    void on_frame(Endpoint endpoint, std::span<const std::uint8_t> frame,
                  TimestampUs now) noexcept {
        if (!matches(endpoint) || !requested_ || frame.size() < 9 ||
            frame[2] != crsf::CRSF_FRAMETYPE_MSP_RESP ||
            frame[3] != crsf::CRSF_ADDRESS_RADIO_TRANSMITTER || frame[4] != address(device_) ||
            (frame[5] & 0x70) != msp_v1_start || frame[7] != rxtx_config ||
            frame.size() - 9 < frame[6] || (frame[6] != 0 && frame[8] != uid_subcmd)) {
            return;
        }
        if ((frame[5] & 0x80) != 0) {
            complete_read(now, Status::rejected);
            return;
        }
        if (frame[6] < 1 + Uid{}.size()) return;
        Uid value{};
        std::copy_n(frame.begin() + 9, value.size(), value.begin());
        result(device_).uid = value;
        // Without deriving the expected phrase UID, readback is not write confirmation.
        if (operation_ == Operation::write_phrase) {
            complete_read(now, Status::sent);
        } else if (operation_ != Operation::write_uid ||
                   std::equal(value.begin(), value.end(), data_.begin())) {
            complete_read(now, Status::confirmed);
        }
    }

  private:
    enum class Operation : std::uint8_t { bind, read, write_uid, write_phrase };
    enum class Phase : std::uint8_t { idle, send, settle, request, response };
    struct Result {
        Status status{};
        std::optional<Uid> uid{};
        bool written{};
    };
    inline static constexpr DurationUs settle_time{1'000'000};
    inline static constexpr DurationUs retry_interval{500'000};
    inline static constexpr DurationUs retry_window{6'000'000};
    inline static constexpr std::uint8_t msp_v1_start = 0x30;
    inline static constexpr std::uint8_t rxtx_config = 0x2D;
    inline static constexpr std::uint8_t uid_subcmd = 0;
    inline static constexpr std::uint8_t bind_phrase = 1;

    static std::uint8_t command_crc(std::span<const std::uint8_t> bytes) noexcept {
        std::uint8_t crc{};
        for (const auto byte : bytes) {
            crc ^= byte;
            for (unsigned i = 0; i < 8; ++i) {
                crc = static_cast<std::uint8_t>((std::uint32_t{crc} << 1) ^
                                                ((crc & 0x80) ? 0xBAU : 0U));
            }
        }
        return crc;
    }
    static constexpr std::uint8_t address(Target target) noexcept {
        return target == Target::rx ? crsf::CRSF_ADDRESS_CRSF_RECEIVER
                                    : crsf::CRSF_ADDRESS_CRSF_TRANSMITTER;
    }
    [[nodiscard]] bool matches(Endpoint endpoint) const noexcept {
        return busy() && endpoint_ == endpoint;
    }
    [[nodiscard]] static constexpr std::size_t index(Target target) noexcept {
        return target == Target::rx ? 1 : 0;
    }
    Result& result(Target target) noexcept { return results_[index(target)]; }
    const Result& result(Target target) const noexcept { return results_[index(target)]; }

    bool start(Endpoint endpoint, Target target, Operation operation) noexcept {
        if (!endpoint || busy() ||
            (target != Target::tx && target != Target::rx && target != Target::both)) {
            return false;
        }
        endpoint_ = endpoint;
        target_ = target;
        operation_ = operation;
        results_ = {};
        if (target != Target::rx) result(Target::tx).status = Status::sending;
        if (target != Target::tx) result(Target::rx).status = Status::sending;
        status_ = Status::sending;
        queue(target == Target::both ? Target::rx : target,
              operation == Operation::read ? Phase::request : Phase::send, {});
        timed_ = false;
        return true;
    }
    void queue(Target device, Phase phase, TimestampUs now) noexcept {
        device_ = device;
        phase_ = phase;
        started_ = now;
        requested_ = false;
    }
    void complete_read(TimestampUs now, Status status) noexcept {
        result(device_).status = status;
        if (target_ != Target::both) {
            finish(status);
        } else if (operation_ == Operation::read && device_ == Target::rx) {
            queue(Target::tx, Phase::request, now);
        } else if (operation_ != Operation::read && device_ == Target::tx) {
            // RX can only answer after TX has adopted the new UID and the link comes back.
            queue(Target::rx, Phase::request, now);
        } else {
            const auto tx = result(Target::tx).status;
            const auto rx = result(Target::rx).status;
            finish(tx == Status::rejected || rx == Status::rejected ? Status::rejected :
                   tx == Status::timeout || rx == Status::timeout ? Status::timeout :
                   operation_ == Operation::write_phrase ? Status::sent :
                   Status::confirmed);
        }
    }
    void abort(Status status) noexcept {
        if (!busy()) return;
        for (auto& result : results_) {
            if (result.status == Status::sending) result.status = status;
        }
        finish(status);
    }
    void finish(Status status) noexcept {
        status_ = status;
        phase_ = Phase::idle;
        endpoint_ = nullptr;
        data_.fill(0);
        data_size_ = 0;
    }

    Endpoint endpoint_{};
    TimestampUs started_{}, last_sent_{};
    std::array<Result, 2> results_{};
    std::array<std::uint8_t, phrase_max> data_{};
    std::uint8_t data_size_{};
    Target target_{}, device_{};
    Status status_{};
    Operation operation_{};
    Phase phase_{};
    bool timed_{}, requested_{};
};

inline constinit ElrsBindTransport elrs_bind_transport{};

} // namespace coretx::firmware
