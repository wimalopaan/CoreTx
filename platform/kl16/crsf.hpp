// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/crsf_link.hpp"
#include "coretx/radio/crsf_compact_config.hpp"
#include "coretx/radio/multiswitch.hpp"
#include "platform/kl16/dma.hpp"

namespace coretx::kl16 {

template <typename Io, Pin Power> struct CrsfUart0 {
    inline static constexpr Pin tx{Port::a, 2};
    inline static constexpr Pin rx{Port::a, 1};
    using firmware_error = firmware::CrsfError;

    static void set_power_inverted(const bool inverted) noexcept {
        power_inverted_ = inverted;
        output<Io>(Power, inverted);
    }

    [[nodiscard]] static bool set_baud(const std::size_t index) noexcept {
        if (enabled_ || index >= baudrates.size()) {
            return false;
        }
        baud_index_ = static_cast<std::uint8_t>(index);
        return true;
    }

    static void initialize(const TimestampUs now) noexcept {
        power_off();
        Io::write32(registers::scgc4, Io::read32(registers::scgc4) | (1U << 10));
        Io::write32(registers::sopt2, (Io::read32(registers::sopt2) & ~(3U << 26)) |
                                        (1U << 26) | (1U << 16));
        Io::write32(registers::sopt5, Io::read32(registers::sopt5) & ~0x00010007U);
        Io::write8(c2, 0);
        Io::write8(bdh, 0);
        Io::write8(bdl, baudrates[baud_index_].divider);
        Io::write8(c1, 0);
        Io::write8(c3, 0);
        Io::write8(c4, baudrates[baud_index_].osr);
        Io::write8(c5, 0xA0); // Route RDRF and TDRE requests to DMA.
        Io::write8(s2, 0xC0); // Clear edge/break indicators, non-inverted RX.
        flush_rx();
        Io::write32(pcr(rx), 0x203);
        Io::write32(pcr(tx), 0x200);
        Rx::start();
        Io::write8(c2, uart_enable);
        last_frame_ = now;
        tx_started_ = now;
        sent_channels_ = false;
        last_aux_multiswitch_ = false;
        enabled_ = true;
        drive<Io>(Power, !power_inverted_);
    }

    static void power_off() noexcept {
        drive<Io>(Power, power_inverted_);
        if (Io::read32(registers::scgc4) & (1U << 10)) {
            Io::write8(c2, 0);
        }
        Rx::stop();
        Tx::stop();
        input<Io>(tx);
        input<Io>(rx);
        enabled_ = false;
        telemetry_.invalidate();
        config_.close();
    }

    [[nodiscard]] static const crsf::Telemetry& telemetry() noexcept { return telemetry_; }
    [[nodiscard]] static crsf::config::CompactClient& config() noexcept { return config_; }
    [[nodiscard]] static firmware_error error() noexcept {
        return enabled_ ? firmware_error::none : firmware_error::not_initialized;
    }

    static firmware_error service(const TimestampUs now, const crsf::Channels& channels,
                                  const bool valid, const TimestampUs sampled_at,
                                  coretx::multiswitch::Pages* const pages) noexcept {
        if (!enabled_) {
            return firmware_error::not_initialized;
        }
        std::array<std::uint8_t, crsf::CRSF_MAX_PACKET_LEN> incoming;
        const auto count = Rx::read(incoming);
        if (((RxChannel::state() | Tx::state()) & dma::errors) != 0) {
            power_off();
            return firmware_error::dma;
        }
        if (!count || (Io::read8(s1) & errors) != 0) {
            Rx::stop();
            flush_rx();
            Rx::start();
            telemetry_.invalidate();
            config_.reset_stream();
        } else {
            for (std::size_t i{}; i < *count; ++i) {
                telemetry_.push(incoming[i], now, config_);
            }
        }
        telemetry_.service(now, config_);
        config_.service(now);
        const auto elapsed = now - last_frame_;
        if ((Tx::state() & dma::count_mask) != 0 || (Io::read8(s1) & tx_complete) == 0) {
            if (now - tx_started_ >= DurationUs{16'000}) {
                power_off();
                return firmware_error::timeout;
            }
            return firmware_error::none;
        }
        if (!valid) {
            return firmware_error::none;
        }
        if (elapsed >= period()) {
            if (!fresh(now, sampled_at, crsf::ChannelsFrame{}.size())) {
                return firmware_error::none;
            }
            const auto frame = crsf::encode(channels);
            std::ranges::copy(frame, packet_.begin());
            last_frame_ = now;
            sent_channels_ = true;
            transmit(now, frame.size());
        } else if (sent_channels_) {
            transmit_aux(now, sampled_at, pages);
        }
        return firmware_error::none;
    }

    static void dma_rx_interrupt() noexcept { Rx::interrupt(); }

  private:
    static void transmit_aux(TimestampUs now, const TimestampUs sampled_at,
                             coretx::multiswitch::Pages* const pages) noexcept {
        const auto started = Io::now_us();
        const auto config_size = config_.next_frame_size();
        std::optional<std::size_t> slot;
        if constexpr (firmware::features::multiswitch) {
            if (pages && (config_size == 0 || !last_aux_multiswitch_)) {
                slot = pages->due(now);
            }
        }
        const auto size = slot ? coretx::multiswitch::Frame{}.size() : config_size;
        if (!size || !fits(now, sampled_at, size)) {
            return;
        }
        if (slot) {
            const auto frame = pages->frame(*slot);
            std::ranges::copy(frame, packet_.begin());
        } else if (config_.next_frame(now, packet_) != size) {
            config_.defer_frame();
            return;
        }
        now = now + DurationUs{Io::now_us() - started};
        if (!fits(now, sampled_at, size)) {
            if (!slot) {
                config_.defer_frame();
            }
            return;
        }
        transmit(now, size);
        last_aux_multiswitch_ = slot.has_value();
        if (slot) {
            pages->sent(*slot, now);
        }
    }

    [[nodiscard]] static DurationUs period() noexcept {
        return baud_index_ == 0 ? firmware::crsf_baudrates[0].period_us
                                : firmware::crsf_baudrates[1].period_us;
    }

    [[nodiscard]] static DurationUs wire_time(const std::size_t size) noexcept {
        return DurationUs{static_cast<std::uint32_t>(size * baudrates[baud_index_].byte_us)};
    }

    [[nodiscard]] static bool fresh(const TimestampUs now, const TimestampUs sample,
                                    const std::size_t size) noexcept {
        return (now - sample).count() < 10'000U - wire_time(size).count();
    }

    [[nodiscard]] static bool fits(const TimestampUs now, const TimestampUs sample,
                                   const std::size_t size) noexcept {
        return fresh(now, sample, size) &&
               (now - last_frame_) + wire_time(size) + DurationUs{100} < period();
    }

    static void transmit(const TimestampUs now, const std::size_t size) noexcept {
        tx_started_ = now;
        Tx::start(reinterpret_cast<std::uintptr_t>(packet_.data()), data,
                  static_cast<std::uint32_t>(size), dma::src_increment);
    }

    static void flush_rx() noexcept {
        const auto status = Io::read8(s1);
        (void)Io::read8(data);
        Io::write8(s1, static_cast<std::uint8_t>(status & errors));
    }

    static constexpr std::uintptr_t base = 0x4006A000;
    static constexpr auto bdh = base, bdl = base + 1, c1 = base + 2, c2 = base + 3;
    static constexpr auto s1 = base + 4, s2 = base + 5, c3 = base + 6, data = base + 7;
    static constexpr auto c4 = base + 0xA, c5 = base + 0xB;
    using RxChannel = DmaChannel<Io, 0, 2>;
    using Rx = UartDmaRx<Io, RxChannel, data, 4>;
    using Tx = DmaChannel<Io, 1, 3>;
    static constexpr std::uint8_t errors = 0x0F, tx_complete = 1U << 6;
    static constexpr std::uint8_t uart_enable = 0xAC; // TIE, RIE, TE, RE
    struct Baud {
        std::uint8_t divider, osr, byte_us;
    };
    // At 48 MHz, round each 8N1 byte time up for channel/auxiliary scheduling.
    inline static constexpr std::array<Baud, firmware::i6_crsf_baud_count> baudrates{{
        {26, 15, 87}, {12, 9, 25}, {5, 22, 24}, {6, 18, 24}
    }};
    inline static std::uint8_t baud_index_{firmware::crsf_default_baudrate_index};
    inline static bool power_inverted_{};
    inline static bool enabled_{};
    inline static bool sent_channels_{};
    inline static bool last_aux_multiswitch_{};
    inline static crsf::config::Frame packet_{};
    inline static crsf::Telemetry telemetry_{};
    inline static crsf::config::CompactClient config_{};
    inline static TimestampUs last_frame_{};
    inline static TimestampUs tx_started_{};
};

} // namespace coretx::kl16
