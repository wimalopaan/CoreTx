// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/elrs_bind_transport.hpp"
#include "coretx/features.hpp"
#include "coretx/radio/crsf_baud.hpp"
#include "coretx/radio/crsf_config.hpp"

namespace coretx::firmware {

using coretx::literals::operator""_us;

using crsf::CrsfBaud;
using crsf::crsf_baudrates;
using crsf::crsf_default_baudrate_index;

inline constexpr auto i6_crsf_baud_count = crsf_baudrates.size();
inline constexpr auto crsf_selectable_baudrates =
    (features::x9e || features::pocket || features::t12) ? crsf::stm32_baudrate_count
                                                        : crsf_baudrates.size();

[[nodiscard]] constexpr std::uint8_t supported_crsf_baud(const std::uint8_t index) noexcept {
    return index < crsf_selectable_baudrates ? index : crsf_default_baudrate_index;
}

enum class CrsfError : std::uint8_t { none, not_initialized, ready, dma, timeout, sequence };

template <typename Client, Client* ExternalClient = nullptr> struct CrsfLink {
    inline static constexpr DurationUs freshness_us{10'000};
    inline static constexpr std::uint32_t byte_time_numerator = 10'000'000U; // 8N1.

    [[nodiscard]] static constexpr DurationUs wire_time(const std::size_t size,
                                                        const std::uint32_t baud) noexcept {
        return DurationUs{
            static_cast<std::uint32_t>((size * byte_time_numerator + baud - 1U) / baud)};
    }
    constexpr void service(TimestampUs now) noexcept {
#if CORETX_ELRS_BIND_MANAGER
        Receiver receiver{*this};
        telemetry.service(now, receiver);
#else
        telemetry.service(now, configuration());
#endif
        configuration().service(now);
    }
    constexpr void receive(std::uint8_t byte, TimestampUs now) noexcept {
#if CORETX_ELRS_BIND_MANAGER
        Receiver receiver{*this};
        telemetry.push(byte, now, receiver);
#else
        telemetry.push(byte, now, configuration());
#endif
    }
    constexpr void receive_buffered(std::uint8_t byte, TimestampUs now) noexcept {
#if CORETX_ELRS_BIND_MANAGER
        Receiver receiver{*this};
        telemetry.push_buffered(byte, now, receiver);
#else
        telemetry.push_buffered(byte, now, configuration());
#endif
    }
#if CORETX_ELRS_BIND_MANAGER
    constexpr void on_bind_frame(std::span<const std::uint8_t> packet, TimestampUs now) noexcept {
        if (packet[2] == crsf::CRSF_FRAMETYPE_MSP_RESP) {
            elrs_bind_transport.on_frame(&configuration(), packet, now);
        }
    }
    constexpr void bind_transport_lost() noexcept {
        elrs_bind_transport.transport_lost(&configuration());
    }
    [[nodiscard]] constexpr std::size_t bind_frame_size() noexcept {
        return elrs_bind_transport.next_frame_size(&configuration());
    }
    [[nodiscard]] constexpr std::size_t prepare_bind_frame() noexcept {
        return elrs_bind_transport.prepare_frame(&configuration(), frame);
    }
    constexpr void bind_frame_sent(TimestampUs now) noexcept {
        elrs_bind_transport.frame_sent(&configuration(), now);
    }
#endif
    constexpr void reset_stream() noexcept {
        telemetry.reset_stream();
        configuration().reset_stream();
    }
    constexpr std::size_t prepare_channels(const crsf::Channels& channels,
                                           std::optional<bool> arm_switch = std::nullopt) noexcept {
        const auto packet = crsf::encode(channels, arm_switch);
        std::ranges::copy(packet.bytes(), frame.begin());
        return packet.size;
    }
    [[nodiscard]] constexpr bool channels_due(TimestampUs now, DurationUs period) const noexcept {
        return !sent_ || since_channels(now) >= period;
    }
    [[nodiscard]] constexpr DurationUs since_channels(TimestampUs now) const noexcept {
        return now - channels_started_;
    }
    [[nodiscard]] constexpr bool channels_recent(const TimestampUs now) const noexcept {
        return sent_ && since_channels(now) < DurationUs{35'000};
    }
    constexpr void channels_sent(TimestampUs now) noexcept {
        channels_started_ = now;
        sent_ = true;
    }
    constexpr void reset_schedule() noexcept { sent_ = false; }

    crsf::config::Frame frame{};
    crsf::Telemetry telemetry{};
    struct NoLocalClient {};
    [[no_unique_address]] std::conditional_t<ExternalClient == nullptr, Client, NoLocalClient> config{};
    constexpr Client& configuration() noexcept {
        if constexpr (ExternalClient == nullptr) {
            return config;
        } else {
            return *ExternalClient;
        }
    }

  private:
#if CORETX_ELRS_BIND_MANAGER
    struct Receiver {
        using ReceiveMspResponses = void;
        CrsfLink& link;
        constexpr void on_frame(std::span<const std::uint8_t> packet, TimestampUs now) noexcept {
            if (packet[2] == crsf::CRSF_FRAMETYPE_MSP_RESP) link.on_bind_frame(packet, now);
            else link.configuration().on_frame(packet, now);
        }
    };
#endif
    TimestampUs channels_started_{};
    bool sent_{};
};

} // namespace coretx::firmware
