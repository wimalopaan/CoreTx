// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/usb_protocol.hpp"
#include "platform/kl16/dma.hpp"

#include <algorithm>

namespace coretx::kl16 {

template <typename Io> struct Uart2 {
    inline static constexpr Pin tx{Port::e, 16};
    inline static constexpr Pin rx{Port::e, 17};

    static void initialize() noexcept {
        Io::write32(registers::scgc4, Io::read32(registers::scgc4) | (1U << 12));
        Io::write32(registers::scgc5, Io::read32(registers::scgc5) | (1U << 13));
        disable();
        Io::write8(bdh, 0);
        Io::write8(bdl, 13); // 24 MHz bus / (16 * 13) = 115384 baud.
        Io::write8(c1, 0);
        Io::write8(s2, 0xC0); // Clear edge/break flags; keep normal polarity.
        Io::write8(c3, 0);
        Io::write8(c4, 0xA0); // Route RDRF and TDRE requests to DMA.
    }

    static void set_enabled(const bool enabled) noexcept {
        if (enabled == connected()) {
            return;
        }
        if (!enabled) {
            disable();
            return;
        }
        Io::write32(pcr(rx), 0x303);
        Io::write32(pcr(tx), 0x300);
        Rx::start();
        enabled_ = true;
        Io::write8(c2, 0xAC); // TIE, RIE, TE, RE
    }

    [[nodiscard]] static bool connected() noexcept { return enabled_; }

    static std::size_t read(std::uint8_t* bytes, const std::size_t size) noexcept {
        if (!enabled_ || failed_) {
            return 0;
        }
        if ((Io::read8(s1) & errors) != 0) {
            failed_ = true;
            return 0;
        }
        const auto count = Rx::read({bytes, size});
        failed_ = !count;
        return count.value_or(0);
    }

    static std::size_t write(const std::uint8_t* bytes, const std::size_t size) noexcept {
        if (!enabled_ || size == 0 || (Tx::state() & (dma::count_mask | dma::errors)) != 0 ||
            (Io::read8(s1) & tx_complete) == 0) {
            return 0;
        }
        const auto count = std::min(size, output_.size());
        std::copy_n(bytes, count, output_.begin());
        Tx::start(reinterpret_cast<std::uintptr_t>(output_.data()), data,
                  static_cast<std::uint32_t>(count), dma::src_increment);
        return count;
    }

    static bool take_error() noexcept {
        if (!enabled_ || (!failed_ && !Rx::failed() && (Tx::state() & dma::errors) == 0 &&
                          (Io::read8(s1) & errors) == 0)) {
            return false;
        }
        Rx::stop();
        Tx::stop();
        flush_rx();
        failed_ = false;
        Rx::start();
        return true;
    }

    static void dma_rx_interrupt() noexcept { Rx::interrupt(); }

  private:
    static void disable() noexcept {
        Io::write8(c2, 0);
        Rx::stop();
        Tx::stop();
        flush_rx();
        input<Io>(tx);
        input<Io>(rx);
        failed_ = false;
        enabled_ = false;
    }
    static void flush_rx() noexcept {
        (void)Io::read8(s1);
        (void)Io::read8(data);
    }

    static constexpr std::uintptr_t base = 0x4006C000;
    static constexpr auto bdh = base, bdl = base + 1, c1 = base + 2, c2 = base + 3;
    static constexpr auto s1 = base + 4, s2 = base + 5, c3 = base + 6, data = base + 7, c4 = base + 8;
    using Rx = UartDmaRx<Io, DmaChannel<Io, 2, 6>, data, 3>;
    using Tx = DmaChannel<Io, 3, 7>;
    static constexpr std::uint8_t errors = 0x0F, tx_complete = 1U << 6;
    inline static std::array<std::uint8_t, firmware::usb::frame_size> output_{};
    inline static bool failed_{};
    inline static bool enabled_{};
};

} // namespace coretx::kl16
