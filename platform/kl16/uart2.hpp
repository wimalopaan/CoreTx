// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/usb_protocol.hpp"
#include "platform/kl16/dma.hpp"
#include "platform/kl16/gpio.hpp"

#include <algorithm>

namespace coretx::kl16 {

template <typename Io> struct Uart2 {
    inline static constexpr Pin tx{Port::e, 16};
    inline static constexpr Pin rx{Port::e, 17};

    static void initialize() noexcept {
        Io::write32(registers::scgc4, Io::read32(registers::scgc4) | SIM_SCGC4_UART2_MASK);
        Io::write32(registers::scgc5, Io::read32(registers::scgc5) | SIM_SCGC5_PORTE_MASK);
        disable();
        Io::write8(bdh, 0);
        Io::write8(bdl, 13); // 24 MHz bus / (16 * 13) = 115384 baud.
        Io::write8(c1, 0);
        Io::write8(s2, UART_S2_RXEDGIF_MASK | UART_S2_LBKDIF_MASK);
        Io::write8(c3, 0);
        Io::write8(c4, UART_C4_RDMAS_MASK | UART_C4_TDMAS_MASK);
    }

    static void set_enabled(const bool enabled) noexcept {
        if (enabled == connected()) {
            return;
        }
        if (!enabled) {
            disable();
            return;
        }
#if CORETX_I6_UART2_DIAGNOSTICS
        fault_snapshot_.source = FaultSource::none;
#endif
        Io::write32(pcr(rx), PORT_PCR_MUX(3) | PORT_PCR_PE_MASK | PORT_PCR_PS_MASK);
        Io::write32(pcr(tx), PORT_PCR_MUX(3));
        Rx::start();
        enabled_ = true;
        Io::write8(c2, uart_enabled);
    }

    [[nodiscard]] static bool connected() noexcept { return enabled_; }

    static std::size_t read(std::uint8_t* bytes, const std::size_t size) noexcept {
        if (!enabled_ || failed_) {
            return 0;
        }
        const auto status = Io::read8(s1);
        if ((status & errors) != 0) {
#if CORETX_I6_UART2_DIAGNOSTICS
            capture_fault(FaultSource::uart_read, status);
#endif
            failed_ = true;
            return 0;
        }
        const auto count = Rx::read({bytes, size});
        failed_ = !count;
#if CORETX_I6_UART2_DIAGNOSTICS
        if (failed_) {
            capture_fault(FaultSource::dma_read, Io::read8(s1));
        }
#endif
        return count.value_or(0);
    }

    static std::size_t write(const std::uint8_t* bytes, const std::size_t size) noexcept {
        if (!enabled_ || size == 0 || (Tx::state() & (dma::count_mask | dma::errors)) != 0 ||
            (Io::read8(s1) & tx_complete) == 0) {
            return 0;
        }
        const auto count = std::min(size, output_.size());
        Io::write8(c2, uart_enabled);
        if (count > 1) {
            std::copy_n(bytes + 1, count - 1, output_.begin());
            Tx::start(reinterpret_cast<std::uintptr_t>(output_.data()), data,
                      static_cast<std::uint32_t>(count - 1), dma::src_increment);
        }
        // Prime the UART before allowing a TDRE request to reach TX DMA.
        (void)Io::read8(s1);
        Io::write8(data, bytes[0]);
        if (count > 1) {
            Io::write8(c2, uart_enabled | tx_dma_enable);
        }
        return count;
    }

    static bool take_error() noexcept {
        if (!enabled_ || (!failed_ && !Rx::failed() && (Tx::state() & dma::errors) == 0 &&
                          (Io::read8(s1) & errors) == 0)) {
            return false;
        }
#if CORETX_I6_UART2_DIAGNOSTICS
        capture_fault(FaultSource::recovery, Io::read8(s1));
#endif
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

    static constexpr auto bdh = UART2_BASE + offsetof(UART_Type, BDH);
    static constexpr auto bdl = UART2_BASE + offsetof(UART_Type, BDL);
    static constexpr auto c1 = UART2_BASE + offsetof(UART_Type, C1);
    static constexpr auto c2 = UART2_BASE + offsetof(UART_Type, C2);
    static constexpr auto s1 = UART2_BASE + offsetof(UART_Type, S1);
    static constexpr auto s2 = UART2_BASE + offsetof(UART_Type, S2);
    static constexpr auto c3 = UART2_BASE + offsetof(UART_Type, C3);
    static constexpr auto data = UART2_BASE + offsetof(UART_Type, D);
    static constexpr auto c4 = UART2_BASE + offsetof(UART_Type, C4);
    using RxChannel = DmaChannel<Io, 2, 6>;
    using Rx = UartDmaRx<Io, RxChannel, data, 3>;
    using Tx = DmaChannel<Io, 3, 7>;
    static constexpr std::uint8_t errors = UART_S1_PF_MASK | UART_S1_FE_MASK |
                                           UART_S1_NF_MASK | UART_S1_OR_MASK;
    static constexpr std::uint8_t tx_complete = UART_S1_TC_MASK;
    static constexpr std::uint8_t uart_enabled = UART_C2_RIE_MASK | UART_C2_TE_MASK | UART_C2_RE_MASK;
    static constexpr std::uint8_t tx_dma_enable = UART_C2_TIE_MASK;
    inline static std::array<std::uint8_t, firmware::usb::frame_size> output_{};
    inline static bool failed_{};
    inline static bool enabled_{};

#if CORETX_I6_UART2_DIAGNOSTICS
    enum class FaultSource : std::uint32_t { none, uart_read, dma_read, recovery };
    struct FaultSnapshot {
        FaultSource source;
        std::uint32_t uart_status;
        std::uint32_t rx_state;
        std::uint32_t rx_destination;
        std::uint32_t tx_state;
    };
    inline static volatile FaultSnapshot fault_snapshot_{};

    [[gnu::noinline]] static void capture_fault(const FaultSource source,
                                              const std::uint8_t status) noexcept {
        if (fault_snapshot_.source == FaultSource::none) {
            fault_snapshot_.uart_status = status;
            fault_snapshot_.rx_state = RxChannel::state();
            fault_snapshot_.rx_destination = Io::read32(RxChannel::destination);
            fault_snapshot_.tx_state = Tx::state();
            fault_snapshot_.source = source;
        }
    }
#endif
};

} // namespace coretx::kl16
