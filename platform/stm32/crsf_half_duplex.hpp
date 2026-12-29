// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32/usart_baud.hpp"

#include "boards/common/crsf_link.hpp"
#include "coretx/radio/multiswitch.hpp"

#include <initializer_list>

namespace coretx::stm32 {

// USART2 with DMA1 streams 5/6 on STM32F2/F4. Include the target's CMSIS registers first.
template <typename Io, typename Bay, typename Client, typename DiscoveryClient = Client,
          bool Multi = false, DiscoveryClient* ExternalDiscovery = nullptr>
class CrsfHalfDuplex {
    using Error = firmware::CrsfError;
    using Link = firmware::CrsfLink<Client>;
    using Usart = USART_TypeDef;
    using Stream = DMA_Stream_TypeDef;

  public:
    using Discovery = DiscoveryClient;
    static constexpr auto rx_irq = DMA1_Stream5_IRQn, tx_irq = DMA1_Stream6_IRQn;
    static constexpr auto usart_irq = USART2_IRQn;

    static void power_off() noexcept {
#if CORETX_ELRS_BIND_MANAGER
        link_.bind_transport_lost();
#endif
        for (const auto irq : {usart_irq, rx_irq, tx_irq}) {
            Io::disable_irq(irq);
            Io::clear_pending_irq(irq);
        }
        if ((Io::read32(apb1) & RCC_APB1ENR_USART2EN) != 0) {
            Io::write32(cr1, 0);
            Io::write32(cr3, 0);
            Io::write32(rx_dma + offsetof(Stream, CR), 0);
            Io::write32(tx_dma + offsetof(Stream, CR), 0);
        }
        Bay::power_off();
        transmitting_ = false;
        error_ = Error::not_initialized;
    }

    static void initialize(const TimestampUs now) noexcept {
        power_off();
        Io::write32(apb1, Io::read32(apb1) | RCC_APB1ENR_USART2EN);
        Io::write32(ahb1, Io::read32(ahb1) | RCC_AHB1ENR_DMA1EN);
        (void)Io::read32(apb1);
        (void)Io::read32(ahb1);
        Bay::alternate();
        if constexpr (Multi) {
            discovery_.close();
            if (config_bound_) link_.config.close();
        } else {
            link_.config.close();
        }
        link_.telemetry = {};
        requested_ = firmware::crsf_default_baudrate_index;
        powered_at_ = now;
        if (configure_link(now)) {
            Bay::power_on();
        }
    }

    static void set_power_inverted(bool) noexcept {} // Fixed bay polarity.

    static Discovery& discovery() noexcept requires(Multi) { return discovery_; }
    static void bind_config(const bool bound) noexcept requires(Multi) { config_bound_ = bound; }

    static bool set_baud(const std::size_t index, TimestampUs) noexcept {
        if (error_ != Error::none || index >= firmware::crsf_selectable_baudrates) {
            if constexpr (Bay::fail_on_invalid_baud) {
                if (error_ == Error::none) (void)fail(Error::sequence);
            }
            return false;
        }
        requested_ = index;
        return true;
    }

    static Error service(TimestampUs now, const crsf::Channels& channels, const bool valid,
                         const TimestampUs sampled_at, multiswitch::Pages* const pages,
                         std::optional<bool> arm_switch = std::nullopt) noexcept {
        if (error_ != Error::none) {
            return error_;
        }
        if (dma_fault_ != 0) {
            return fail(Error::dma);
        }
        if (transmitting_ && now - transmit_started_ >= DurationUs{10'000}) {
            dma_fault_ = Io::read32(dma_status) & DMA_HISR_FEIF6;
            return fail(dma_fault_ != 0 ? Error::dma : Error::timeout);
        }
        const bool discard_rx =
            Bay::discard_on_uart_error && !transmitting_ && acknowledge_rx_errors();
        if (discard_rx) {
            drop_rx(now, produced());
        } else {
            receive(now);
        }
        if constexpr (!Bay::discard_on_uart_error) {
            if (!transmitting_) {
                (void)acknowledge_rx_errors();
            }
        }
        if constexpr (Multi) {
            Receiver receiver;
            link_.telemetry.service(now, receiver);
            discovery_.service(now);
            if (config_bound_) link_.config.service(now);
        } else {
            link_.service(now);
        }
        if (discard_rx) {
            return error_;
        }
        now = TimestampUs{Io::now_us()};
        if (transmitting_) {
            return error_;
        }
        if (requested_ != active_) {
            (void)configure_link(now);
            return error_;
        }
        if (!valid || now - sampled_at >= Link::freshness_us ||
            now - powered_at_ < DurationUs{250'000}) {
            return error_;
        }
        const auto period = baud().period_us;
        if (link_.channels_due(now, period)) {
            const auto size = crsf::channels_frame_size(arm_switch);
            if (now - received_at_ < rx_quiet ||
                !fresh(now, sampled_at, size)) {
                return error_;
            }
            link_.prepare_channels(channels, arm_switch);
            if (send(now, size)) {
                link_.channels_sent(now);
            }
        } else if (link_.since_channels(now) >= DurationUs{1'000}) {
            send_aux(now, sampled_at, pages);
        }
        return error_;
    }

    static void rx_interrupt() noexcept {
        const auto flags = Io::read32(dma_status);
        Io::write32(dma_clear, rx_flags);
        if ((flags & DMA_HISR_TCIF5) != 0) {
            rx_laps_ = rx_laps_ + 1U;
        }
        if ((flags & rx_faults) != 0) {
            dma_fault_ = flags & rx_faults;
        }
    }

    static void tx_interrupt() noexcept {
        const auto flags = Io::read32(dma_status);
        Io::write32(dma_clear, tx_flags);
        if ((flags & tx_faults) != 0) {
            dma_fault_ = flags & tx_faults;
        } else if ((flags & DMA_HISR_TCIF6) != 0 && transmitting_) {
            Io::write32(cr3, USART_CR3_DMAR);
            Io::write32(cr1, enabled() | USART_CR1_TCIE);
        }
    }

    static void usart_interrupt() noexcept {
        if ((Io::read32(cr1) & USART_CR1_TCIE) != 0 && (Io::read32(sr) & USART_SR_TC) != 0) {
            Bay::direction(false);
            Io::write32(cr1, listening());
            transmitting_ = false;
        }
    }

    static Error error() noexcept { return error_; }
    static Client& config() noexcept { return link_.config; }
    static crsf::Telemetry& telemetry() noexcept { return link_.telemetry; }
    static bool channels_recent(const TimestampUs now) noexcept { return link_.channels_recent(now); }

  private:
    static constexpr auto apb1 = RCC_BASE + offsetof(RCC_TypeDef, APB1ENR);
    static constexpr auto ahb1 = RCC_BASE + offsetof(RCC_TypeDef, AHB1ENR);
    static constexpr auto sr = USART2_BASE + offsetof(Usart, SR);
    static constexpr auto dr = USART2_BASE + offsetof(Usart, DR);
    static constexpr auto cr1 = USART2_BASE + offsetof(Usart, CR1);
    static constexpr auto cr3 = USART2_BASE + offsetof(Usart, CR3);
    static constexpr auto rx_dma = DMA1_Stream5_BASE, tx_dma = DMA1_Stream6_BASE;
    static constexpr auto dma_status = DMA1_BASE + offsetof(DMA_TypeDef, HISR);
    static constexpr auto dma_clear = DMA1_BASE + offsetof(DMA_TypeDef, HIFCR);
    static constexpr auto rx_faults = DMA_HISR_TEIF5 | DMA_HISR_DMEIF5;
    static constexpr auto tx_faults = DMA_HISR_TEIF6 | DMA_HISR_DMEIF6;
    static constexpr auto rx_flags = rx_faults | DMA_HISR_TCIF5 | DMA_HISR_HTIF5 | DMA_HISR_FEIF5;
    static constexpr auto tx_flags = tx_faults | DMA_HISR_TCIF6 | DMA_HISR_HTIF6 | DMA_HISR_FEIF6;
    static constexpr auto rx_errors = USART_SR_ORE | USART_SR_FE | USART_SR_NE |
                                      (Bay::discard_on_uart_error ? USART_SR_PE : 0U);
    static std::uint32_t enabled() noexcept { return USART_CR1_UE | USART_CR1_TE | oversampling_; }
    static std::uint32_t listening() noexcept { return enabled() | USART_CR1_RE; }
    static constexpr auto dma_channel = DMA_SxCR_CHSEL_2 | DMA_SxCR_MINC |
                                        DMA_SxCR_TCIE | DMA_SxCR_TEIE | DMA_SxCR_DMEIE;
    static constexpr auto pclk = Bay::uart_clock_hz;
    static constexpr auto ring_size = Bay::ring_size;
    static constexpr DurationUs rx_quiet{300};

    inline static constinit Link link_{};
    inline static volatile std::uint8_t ring_[ring_size]{};
    inline static volatile std::uint32_t rx_laps_{}, dma_fault_{};
    inline static volatile bool transmitting_{};
    inline static bool last_aux_multiswitch_{};
    inline static std::uint32_t consumed_{};
    inline static std::size_t active_{}, requested_{};
    inline static std::uint32_t oversampling_{};
    inline static TimestampUs powered_at_{}, transmit_started_{}, received_at_{};
    inline static Error error_{Error::not_initialized};

    struct Receiver {
#if CORETX_ELRS_BIND_MANAGER
        using ReceiveMspResponses = void;
#endif
        void on_frame(const std::span<const std::uint8_t> frame, const TimestampUs now) noexcept {
#if CORETX_ELRS_BIND_MANAGER
            if (frame[2] == crsf::CRSF_FRAMETYPE_MSP_RESP) {
                link_.on_bind_frame(frame, now);
                return;
            }
#endif
            discovery_.on_frame(frame, now);
            if (config_bound_) {
                link_.config.on_frame(frame, now);
            }
        }
    };
    inline static constinit std::conditional_t<ExternalDiscovery == nullptr, Discovery, Discovery&>
        discovery_ = []() -> decltype(auto) {
            if constexpr (ExternalDiscovery == nullptr) {
                return Discovery{};
            } else {
                return *ExternalDiscovery;
            }
        }();
    inline static bool config_bound_{true}, last_aux_config_{};

    static const firmware::CrsfBaud& baud() noexcept { return firmware::crsf_baudrates[active_]; }
    static std::uint32_t divisor() noexcept { return (pclk + baud().rate / 2U) / baud().rate; }

    static DurationUs wire_time(const std::size_t size) noexcept {
        return Link::wire_time(size, pclk / divisor());
    }

    static bool fresh(const TimestampUs now, const TimestampUs sample,
                      const std::size_t size) noexcept {
        if constexpr (Bay::reserve_tx_wire_time) {
            return (now - sample) + wire_time(size) < Link::freshness_us;
        } else {
            return (now - sample) < Link::freshness_us;
        }
    }

    static void send_aux(TimestampUs now, const TimestampUs sample,
                         multiswitch::Pages* const pages) noexcept {
        bool shared{};
        const auto config_size = [&] {
            if constexpr (Multi) {
                const auto discovery_size = discovery_.next_frame_size();
                const auto shared_size = config_bound_ ? link_.config.next_frame_size() : 0U;
                shared = shared_size != 0 && (discovery_size == 0 || !last_aux_config_);
                return shared ? shared_size : discovery_size;
            } else {
                return link_.config.next_frame_size();
            }
        }();
        auto slot = Bay::send_multiswitch && pages != nullptr &&
                    (config_size == 0 || !last_aux_multiswitch_)
            ? pages->due(now) : std::nullopt;
        constexpr auto multiswitch_size = multiswitch::Frame{}.size();
        const auto quiet_at = received_at_ + rx_quiet;
        const bool wait_for_quiet = now - received_at_ < rx_quiet;
        const auto fits_frame = [sample](const TimestampUs at, const std::size_t size,
                                         const bool sends_switches) {
            // Configuration frames do not carry sampled controls.
            return ((!sends_switches && Bay::reserve_tx_wire_time) || fresh(at, sample, size)) &&
                   link_.since_channels(at) + wire_time(size) + DurationUs{300} < baud().period_us;
        };
        if constexpr (Bay::send_multiswitch && Bay::reserve_tx_wire_time) {
            if (slot && config_size != 0 &&
                !fits_frame(wait_for_quiet ? quiet_at : now, multiswitch_size, true)) {
                slot.reset();
            }
        }
        auto size = slot ? multiswitch_size : config_size;
#if CORETX_ELRS_BIND_MANAGER
        const auto bind_size = link_.bind_frame_size();
        const bool bind = bind_size != 0 &&
                          fits_frame(wait_for_quiet ? quiet_at : now, bind_size, false);
        if (bind) {
            slot.reset();
            size = bind_size;
        }
#endif
        const auto fits = [&](const TimestampUs at) { return fits_frame(at, size, slot.has_value()); };
        if (size == 0) {
            return;
        }
        if (wait_for_quiet) {
            if (!Bay::wait_for_rx_quiet || !fits(quiet_at)) {
                return;
            }
            // The next application pass can be too late to use this RC gap.
            do {
                if (produced() != consumed_ || dma_fault_ != 0) {
                    return;
                }
                now = TimestampUs{Io::now_us()};
            } while (now - received_at_ < rx_quiet);
        }
        if (!fits(now)) {
            return;
        }
#if CORETX_ELRS_BIND_MANAGER
        if (bind) {
            if (link_.prepare_bind_frame() == size) {
                now = TimestampUs{Io::now_us()};
                if (fits(now) && send(now, size)) link_.bind_frame_sent(now);
            }
            return;
        }
#endif
        if (slot) {
            const auto frame = pages->frame(*slot);
            std::ranges::copy(frame, link_.frame.begin());
        } else {
            if constexpr (Multi) {
                const auto prepared = shared ? link_.config.next_frame(now, link_.frame)
                                             : discovery_.next_frame(now, link_.frame);
                if (prepared != size) {
                    if (shared) link_.config.defer_frame();
                    else discovery_.defer_frame();
                    return;
                }
            } else {
                if (link_.config.next_frame(now, link_.frame) != size) {
                    link_.config.defer_frame();
                    return;
                }
            }
        }
        now = TimestampUs{Io::now_us()};
        if (!fits(now) || !send(now, size)) {
            if (!slot) {
                if constexpr (Multi) {
                    if (shared) link_.config.defer_frame();
                    else discovery_.defer_frame();
                } else {
                    link_.config.defer_frame();
                }
            }
            return;
        }
        last_aux_multiswitch_ = slot.has_value();
        if (slot) {
            pages->sent(*slot, now);
        }
        else if constexpr (Multi) { last_aux_config_ = shared; }
    }

    static bool configure_link(const TimestampUs now) noexcept {
        Io::disable_irq(rx_irq);
        Io::write32(cr1, 0);
        Io::write32(cr3, 0);
        Io::write32(rx_dma + offsetof(Stream, CR), 0);
        if (!Bay::wait_for(rx_dma + offsetof(Stream, CR), DMA_SxCR_EN, 0) ||
            !Bay::wait_for(tx_dma + offsetof(Stream, CR), DMA_SxCR_EN, 0)) {
            (void)fail(Error::dma);
            return false;
        }
        Io::write32(dma_clear, rx_flags | tx_flags);
        for (const auto irq : {usart_irq, rx_irq, tx_irq}) {
            Io::clear_pending_irq(irq);
        }
        active_ = requested_;
        const auto uart = usart_baud(pclk, baud().rate);
        oversampling_ = uart.over8 ? USART_CR1_OVER8 : 0U;
        Io::write32(cr1, oversampling_);
        Io::write32(USART2_BASE + offsetof(Usart, BRR), uart.brr());
        Io::write32(USART2_BASE + offsetof(Usart, CR2), 0);
        (void)Io::read32(sr);
        (void)Io::read32(dr);
        rx_laps_ = 0;
        consumed_ = 0;
        dma_fault_ = 0;
        last_aux_multiswitch_ = false;
        if constexpr (Multi) {
            link_.telemetry.reset_stream();
            discovery_.reset_stream();
            if (config_bound_) link_.config.reset_stream();
            last_aux_config_ = false;
        } else {
            link_.reset_stream();
        }
        link_.reset_schedule();
        received_at_ = now;
        Io::write32(rx_dma + offsetof(Stream, PAR), dr);
        Io::write32(tx_dma + offsetof(Stream, PAR), dr);
        Io::write32(rx_dma + offsetof(Stream, FCR), 0);
        // Prefetch TX bytes before serving USART requests; keep RX in direct mode.
        Io::write32(tx_dma + offsetof(Stream, FCR), DMA_SxFCR_DMDIS | DMA_SxFCR_FTH);
        Io::write32(rx_dma + offsetof(Stream, M0AR), reinterpret_cast<std::uintptr_t>(ring_));
        Io::write32(rx_dma + offsetof(Stream, NDTR), ring_size);
        Io::write32(rx_dma + offsetof(Stream, CR), dma_channel | DMA_SxCR_CIRC | DMA_SxCR_EN);
        Io::write32(cr3, USART_CR3_DMAR);
        Io::write32(cr1, listening());
        for (const auto irq : {usart_irq, rx_irq, tx_irq}) {
            Io::enable_irq(irq);
        }
        error_ = Error::none;
        return true;
    }

    static std::uint32_t produced() noexcept {
        for (unsigned attempt = 0; attempt < 8; ++attempt) {
            const auto laps = rx_laps_;
            const auto remaining = Io::read32(rx_dma + offsetof(Stream, NDTR));
            if (remaining != 0 && (Io::read32(dma_status) & DMA_HISR_TCIF5) == 0 &&
                laps == rx_laps_) {
                return laps * ring_size + ring_size - remaining;
            }
        }
        dma_fault_ = dma_fault_ | 0x80000000U; // RX cursor could not be sampled coherently.
        return consumed_;
    }

    static void drop_rx(const TimestampUs now, const std::uint32_t head) noexcept {
        consumed_ = head;
        received_at_ = now;
        if constexpr (Multi) {
            link_.telemetry.reset_stream();
            discovery_.reset_stream();
            if (config_bound_) link_.config.reset_stream();
        } else {
            link_.reset_stream();
        }
    }

    static void receive(const TimestampUs now) noexcept {
        const auto head = produced();
        if (head - consumed_ >= ring_size) {
            drop_rx(now, head);
            return;
        }
        for (std::size_t i = 0; i < crsf::CRSF_MAX_PACKET_LEN && consumed_ != head; ++i) {
            if constexpr (Multi) {
                Receiver receiver;
                link_.telemetry.push_buffered(ring_[consumed_++ % ring_size], now, receiver);
            } else {
                link_.receive_buffered(ring_[consumed_++ % ring_size], now);
            }
            received_at_ = now;
        }
    }

    static bool acknowledge_rx_errors() noexcept {
        const auto status = Io::read32(sr);
        if ((status & rx_errors) != 0 && (status & USART_SR_RXNE) == 0) {
            // SR followed by DR clears the flags; leave pending data for DMA.
            (void)Io::read32(dr);
        }
        return (status & rx_errors) != 0;
    }

    static bool send(const TimestampUs now, const std::size_t size) noexcept {
        Io::write32(cr1, enabled());
        const auto status = Io::read32(sr);
        constexpr auto rx_pending = USART_SR_RXNE | (Bay::discard_on_uart_error ? rx_errors : 0U);
        if ((status & rx_pending) != 0 || produced() != consumed_ || dma_fault_ != 0) {
            Io::write32(cr1, listening());
            return false;
        }
        transmit_started_ = now;
        transmitting_ = true;
        Io::write32(dma_clear, tx_flags);
        Io::write32(sr, ~std::uint32_t{USART_SR_TC});
        Io::write32(tx_dma + offsetof(Stream, M0AR),
                    reinterpret_cast<std::uintptr_t>(link_.frame.data()));
        Io::write32(tx_dma + offsetof(Stream, NDTR), size);
        Io::dma_barrier();
        Io::write32(tx_dma + offsetof(Stream, CR),
                    dma_channel | DMA_SxCR_DIR_0 | DMA_SxCR_PL | DMA_SxCR_EN);
        // TXE already requests a byte as soon as DMAT is set. Wait for the FIFO to prefetch.
        for (unsigned attempt = 0; attempt < 128; ++attempt) {
            if (dma_fault_ != 0) {
                (void)fail(Error::dma);
                return false;
            }
            if ((Io::read32(tx_dma + offsetof(Stream, FCR)) & DMA_SxFCR_FS) != DMA_SxFCR_FS_2) {
                Bay::direction(true);
                Io::write32(cr3, USART_CR3_DMAR | USART_CR3_DMAT);
                return true;
            }
        }
        dma_fault_ = dma_fault_ | 0x40000000U; // TX FIFO did not prefetch.
        (void)fail(Error::dma);
        return false;
    }

    static Error fail(const Error error) noexcept {
        power_off();
        if constexpr (Multi) {
            discovery_.transport_lost();
            if (config_bound_) link_.config.transport_lost();
        } else {
            link_.config.close();
        }
        link_.telemetry = {};
        return error_ = error;
    }
};

} // namespace coretx::stm32
