// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/crsf_link.hpp"
#include "coretx/radio/multiswitch.hpp"
#include "platform/kl16/dma.hpp"

namespace coretx::kl16 {

template <typename Io, Pin Power> struct CrsfUart0 {
    inline static constexpr Pin tx{Port::a, 2};
    inline static constexpr Pin rx{Port::a, 1};
    inline static constexpr auto baud = firmware::crsf_baudrates[firmware::crsf_default_baudrate_index];
    using firmware_error = firmware::CrsfError;

    static void initialize(const TimestampUs now) noexcept {
        power_off();
        Io::write32(registers::scgc4, Io::read32(registers::scgc4) | (1U << 10));
        Io::write32(registers::sopt2, (Io::read32(registers::sopt2) & ~(3U << 26)) |
                                        (1U << 26) | (1U << 16));
        Io::write32(registers::sopt5, Io::read32(registers::sopt5) & ~0x00010007U);
        Io::write8(c2, 0);
        Io::write8(bdh, 0);
        Io::write8(bdl, static_cast<std::uint8_t>(48'000'000U / (10U * baud.rate)));
        Io::write8(c1, 0);
        Io::write8(c3, 0);
        Io::write8(c4, 9); // 10 samples per bit.
        Io::write8(c5, 0xA0); // Route RDRF and TDRE requests to DMA.
        Io::write8(s2, 0xC0); // Clear edge/break indicators, non-inverted RX.
        flush_rx();
        Io::write32(pcr(rx), 0x203);
        Io::write32(pcr(tx), 0x200);
        Rx::start();
        Io::write8(c2, uart_enable);
        last_frame_ = now;
        enabled_ = true;
        drive<Io>(Power, true);
    }

    static void power_off() noexcept {
        drive<Io>(Power, false);
        if (Io::read32(registers::scgc4) & (1U << 10)) {
            Io::write8(c2, 0);
        }
        Rx::stop();
        Tx::stop();
        input<Io>(tx);
        input<Io>(rx);
        enabled_ = false;
        telemetry_.invalidate();
    }

    [[nodiscard]] static const crsf::Telemetry& telemetry() noexcept { return telemetry_; }

    static firmware_error service(const TimestampUs now, const crsf::Channels& channels,
                                  const bool valid, const TimestampUs sampled_at,
                                  coretx::multiswitch::Pages*) noexcept {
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
        } else {
            for (std::size_t i{}; i < *count; ++i) {
                telemetry_.push(incoming[i], now);
            }
        }
        telemetry_.service(now);
        const auto elapsed = now - last_frame_;
        if ((Tx::state() & dma::count_mask) != 0 || (Io::read8(s1) & tx_complete) == 0) {
            if (elapsed >= DurationUs{16'000}) {
                power_off();
                return firmware_error::timeout;
            }
            return firmware_error::none;
        }
        constexpr auto wire_time_us = crsf::ChannelsFrame{}.size() * 10'000'000U / baud.rate;
        if (valid && (now - sampled_at) < DurationUs{10'000U - wire_time_us} &&
            elapsed >= baud.period_us) {
            packet_ = crsf::encode(channels);
            last_frame_ = now;
            Tx::start(reinterpret_cast<std::uintptr_t>(packet_.data()), data,
                      packet_.size(), dma::src_increment);
        }
        return firmware_error::none;
    }

    static void dma_rx_interrupt() noexcept { Rx::interrupt(); }

  private:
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
    inline static bool enabled_{};
    inline static crsf::ChannelsFrame packet_{};
    inline static crsf::Telemetry telemetry_{};
    inline static TimestampUs last_frame_{};
};

} // namespace coretx::kl16
