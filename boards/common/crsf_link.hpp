// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/features.hpp"
#include "coretx/radio/crsf_config.hpp"

namespace coretx::firmware {

using coretx::literals::operator""_us;

struct CrsfBaud {
    std::uint32_t rate{};
    DurationUs period_us{};
};

inline constexpr std::array crsf_baudrates{
    CrsfBaud{115'200, 16'000_us},  CrsfBaud{400'000, 4'000_us},  CrsfBaud{416'666, 4'000_us},
    CrsfBaud{420'000, 4'000_us},   CrsfBaud{921'600, 2'000_us},  CrsfBaud{1'870'000, 2'000_us},
    CrsfBaud{3'750'000, 2'000_us}, CrsfBaud{5'250'000, 2'000_us}};
inline constexpr std::size_t crsf_default_baudrate_index = 1; // 400 kbaud RC-to-TX default.
inline constexpr auto i6_crsf_baud_count = crsf_baudrates.size();
inline constexpr auto crsf_selectable_baudrates =
    (features::t12 || features::x9e) ? 4U : crsf_baudrates.size();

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
        telemetry.service(now, configuration());
        configuration().service(now);
    }
    constexpr void receive(std::uint8_t byte, TimestampUs now) noexcept {
        telemetry.push(byte, now, configuration());
    }
    constexpr void reset_stream() noexcept {
        telemetry.reset_stream();
        configuration().reset_stream();
    }
    constexpr void prepare_channels(const crsf::Channels& channels) noexcept {
        const auto packet = crsf::encode(channels);
        std::ranges::copy(packet, frame.begin());
    }
    [[nodiscard]] constexpr bool channels_due(TimestampUs now, DurationUs period) const noexcept {
        return !sent_ || since_channels(now) >= period;
    }
    [[nodiscard]] constexpr DurationUs since_channels(TimestampUs now) const noexcept {
        return now - channels_started_;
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
    TimestampUs channels_started_{};
    bool sent_{};
};

} // namespace coretx::firmware
