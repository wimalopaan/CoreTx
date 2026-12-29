// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/crsf_link.hpp"
#include "coretx/radio/multiswitch.hpp"
#include "platform/stm32/usart_baud.hpp"
#include "platform/stm32f4/clock.hpp"
#include "platform/stm32f4/gpio.hpp"

#include <initializer_list>

namespace coretx::stm32f4 {

struct CrsfUsart1 {
    static constexpr auto clock = RCC_BASE + offsetof(RCC_TypeDef, APB2ENR);
    static constexpr auto clock_enable = RCC_APB2ENR_USART1EN;
    static constexpr auto dma_clock_enable = RCC_AHB1ENR_DMA2EN;
    static constexpr auto base = USART1_BASE;
    static constexpr auto rx_dma = DMA2_Stream2_BASE, tx_dma = DMA2_Stream7_BASE;
    static constexpr auto rx_irq = DMA2_Stream2_IRQn, tx_irq = DMA2_Stream7_IRQn;
    static constexpr auto usart_irq = USART1_IRQn;
    static constexpr auto rx_status = DMA2_BASE + offsetof(DMA_TypeDef, LISR);
    static constexpr auto rx_clear = DMA2_BASE + offsetof(DMA_TypeDef, LIFCR);
    static constexpr auto tx_status = DMA2_BASE + offsetof(DMA_TypeDef, HISR);
    static constexpr auto tx_clear = DMA2_BASE + offsetof(DMA_TypeDef, HIFCR);
    static constexpr auto rx_faults = DMA_LISR_TEIF2 | DMA_LISR_DMEIF2;
    static constexpr auto tx_faults = DMA_HISR_TEIF7 | DMA_HISR_DMEIF7;
    static constexpr auto rx_flags = rx_faults | DMA_LISR_TCIF2 | DMA_LISR_HTIF2 | DMA_LISR_FEIF2;
    static constexpr auto tx_flags = tx_faults | DMA_HISR_TCIF7 | DMA_HISR_HTIF7 | DMA_HISR_FEIF7;
    static constexpr auto rx_complete = DMA_LISR_TCIF2, tx_complete = DMA_HISR_TCIF7;
    static constexpr auto dma_channel = DMA_SxCR_CHSEL_2;
    static constexpr auto pclk = apb2_clock_hz;
    static constexpr std::uint8_t alternate_function = 7;
    template <typename Pins> static constexpr Pin tx_pin() noexcept { return Pins::internal_module_tx; }
    template <typename Pins> static constexpr Pin rx_pin() noexcept { return Pins::internal_module_rx; }
};

struct CrsfUsart6 {
    static constexpr auto clock = RCC_BASE + offsetof(RCC_TypeDef, APB2ENR);
    static constexpr auto clock_enable = RCC_APB2ENR_USART6EN;
    static constexpr auto dma_clock_enable = RCC_AHB1ENR_DMA2EN;
    static constexpr auto base = USART6_BASE;
    static constexpr auto rx_dma = DMA2_Stream1_BASE, tx_dma = DMA2_Stream6_BASE;
    static constexpr auto rx_irq = DMA2_Stream1_IRQn, tx_irq = DMA2_Stream6_IRQn;
    static constexpr auto usart_irq = USART6_IRQn;
    static constexpr auto rx_status = DMA2_BASE + offsetof(DMA_TypeDef, LISR);
    static constexpr auto rx_clear = DMA2_BASE + offsetof(DMA_TypeDef, LIFCR);
    static constexpr auto tx_status = DMA2_BASE + offsetof(DMA_TypeDef, HISR);
    static constexpr auto tx_clear = DMA2_BASE + offsetof(DMA_TypeDef, HIFCR);
    static constexpr auto rx_faults = DMA_LISR_TEIF1 | DMA_LISR_DMEIF1;
    static constexpr auto tx_faults = DMA_HISR_TEIF6 | DMA_HISR_DMEIF6;
    static constexpr auto rx_flags = rx_faults | DMA_LISR_TCIF1 | DMA_LISR_HTIF1 | DMA_LISR_FEIF1;
    static constexpr auto tx_flags = tx_faults | DMA_HISR_TCIF6 | DMA_HISR_HTIF6 | DMA_HISR_FEIF6;
    static constexpr auto rx_complete = DMA_LISR_TCIF1, tx_complete = DMA_HISR_TCIF6;
    static constexpr auto dma_channel = DMA_SxCR_CHSEL_2 | DMA_SxCR_CHSEL_0;
    static constexpr auto pclk = apb2_clock_hz;
    static constexpr std::uint8_t alternate_function = 8;
    template <typename Pins> static constexpr Pin tx_pin() noexcept { return Pins::second_module_tx; }
    template <typename Pins> static constexpr Pin rx_pin() noexcept { return Pins::second_module_rx; }
};

struct CrsfUsart3 {
    static constexpr auto clock = RCC_BASE + offsetof(RCC_TypeDef, APB1ENR);
    static constexpr auto clock_enable = RCC_APB1ENR_USART3EN;
    static constexpr auto dma_clock_enable = RCC_AHB1ENR_DMA1EN;
    static constexpr auto base = USART3_BASE;
    static constexpr auto rx_dma = DMA1_Stream1_BASE, tx_dma = DMA1_Stream3_BASE;
    static constexpr auto rx_irq = DMA1_Stream1_IRQn, tx_irq = DMA1_Stream3_IRQn;
    static constexpr auto usart_irq = USART3_IRQn;
    static constexpr auto rx_status = DMA1_BASE + offsetof(DMA_TypeDef, LISR);
    static constexpr auto rx_clear = DMA1_BASE + offsetof(DMA_TypeDef, LIFCR);
    static constexpr auto tx_status = DMA1_BASE + offsetof(DMA_TypeDef, LISR);
    static constexpr auto tx_clear = DMA1_BASE + offsetof(DMA_TypeDef, LIFCR);
    static constexpr auto rx_faults = DMA_LISR_TEIF1 | DMA_LISR_DMEIF1;
    static constexpr auto tx_faults = DMA_LISR_TEIF3 | DMA_LISR_DMEIF3;
    static constexpr auto rx_flags = rx_faults | DMA_LISR_TCIF1 | DMA_LISR_HTIF1 | DMA_LISR_FEIF1;
    static constexpr auto tx_flags = tx_faults | DMA_LISR_TCIF3 | DMA_LISR_HTIF3 | DMA_LISR_FEIF3;
    static constexpr auto rx_complete = DMA_LISR_TCIF1, tx_complete = DMA_LISR_TCIF3;
    static constexpr auto dma_channel = DMA_SxCR_CHSEL_2;
    static constexpr auto pclk = apb1_clock_hz;
    static constexpr std::uint8_t alternate_function = 7;
    template <typename Pins> static constexpr Pin tx_pin() noexcept { return Pins::third_module_tx; }
    template <typename Pins> static constexpr Pin rx_pin() noexcept { return Pins::third_module_rx; }
};

// Full-duplex CRSF transport for STM32F4 UART/DMA ports.
template <typename Io, typename Pins, typename Discovery, typename Parameters,
          typename Transport = CrsfUsart6, Discovery* ExternalDiscovery = nullptr>
class CrsfFullDuplex {
    using Error = firmware::CrsfError;
    using Link = firmware::CrsfLink<Discovery, ExternalDiscovery>;
    using Usart = USART_TypeDef;
    using Stream = DMA_Stream_TypeDef;
    using Port = Transport;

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
            config().on_frame(frame, now);
            if (parameters_ != nullptr) {
                parameters_->on_frame(frame, now);
            }
        }
    };

  public:
    static constexpr auto rx_irq = Port::rx_irq, tx_irq = Port::tx_irq;
    static constexpr auto usart_irq = Port::usart_irq;

    static void power_off() noexcept {
#if CORETX_ELRS_BIND_MANAGER
        link_.bind_transport_lost();
#endif
        if constexpr (requires { Port::template power_off<Io, Pins>(); }) {
            Port::template power_off<Io, Pins>();
        }
        for (const auto irq : {usart_irq, rx_irq, tx_irq}) {
            Io::disable_irq(irq);
            Io::clear_pending_irq(irq);
        }
        if ((Io::read32(Port::clock) & Port::clock_enable) != 0) {
            Io::write32(cr1, 0);
            Io::write32(cr3, 0);
            Io::write32(rx_dma + offsetof(Stream, CR), 0);
            Io::write32(tx_dma + offsetof(Stream, CR), 0);
        }
        configure<Io>(Port::template tx_pin<Pins>(), 0);
        configure<Io>(Port::template rx_pin<Pins>(), 0);
        transmitting_ = false;
        error_ = Error::not_initialized;
    }

    static void initialize(const TimestampUs now) noexcept {
        power_off();
        modify<Io>(Port::clock, 0, Port::clock_enable);
        modify<Io>(ahb1, 0, Port::dma_clock_enable);
        (void)Io::read32(Port::clock);
        (void)Io::read32(ahb1);
        alternate<Io>(Port::template tx_pin<Pins>(), Port::alternate_function);
        alternate<Io>(Port::template rx_pin<Pins>(), Port::alternate_function);
        config().close();
        link_.telemetry = {};
        requested_ = firmware::crsf_default_baudrate_index;
        powered_at_ = now;
        if (configure_link()) {
            if constexpr (requires { Port::template power_on<Io, Pins>(); }) {
                Port::template power_on<Io, Pins>();
            }
        }
    }

    static void set_power_inverted(bool) noexcept {}

    // The owner must bind the shared client to at most one transport at a time.
    static void bind_config(Parameters* const client) noexcept { parameters_ = client; }
    static Discovery& config() noexcept { return link_.configuration(); }
    static crsf::Telemetry& telemetry() noexcept { return link_.telemetry; }
    static bool channels_recent(const TimestampUs now) noexcept { return link_.channels_recent(now); }
    static Error error() noexcept { return error_; }

    static bool set_baud(const std::size_t index, TimestampUs) noexcept {
        if (error_ != Error::none || index >= firmware::crsf_selectable_baudrates) {
            return false;
        }
        requested_ = index;
        return true;
    }

    static Error service(const TimestampUs now, const crsf::Channels& channels, const bool valid,
                         const TimestampUs sampled_at, multiswitch::Pages* const pages,
                         std::optional<bool> arm_switch = std::nullopt) noexcept {
        return service_impl(now, channels, valid, sampled_at, pages, arm_switch,
                            [](auto& p, TimestampUs at) { return p.due(at); },
                            [](auto& p, std::size_t i) { return p.frame(i); },
                            [](auto& p, std::size_t i, TimestampUs at) { p.sent(i, at); });
    }

    template <typename Pages>
    static Error service_dual(const TimestampUs now, const crsf::Channels& channels,
                              const bool valid, const TimestampUs sampled_at,
                              Pages* const pages, const std::size_t link,
                              std::optional<bool> arm_switch = std::nullopt) noexcept {
        return service_impl(now, channels, valid, sampled_at, pages, arm_switch,
                            [link](auto& p, TimestampUs at) { return p.due(link, at); },
                            [link](auto& p, std::size_t i) { return p.frame(link, i); },
                            [link](auto& p, std::size_t i, TimestampUs at) {
                                p.sent(link, i, at);
                            });
    }

    static void rx_interrupt() noexcept {
        const auto flags = Io::read32(rx_status);
        Io::write32(rx_clear, rx_flags);
        if ((flags & Port::rx_complete) != 0) {
            rx_laps_ = rx_laps_ + 1U;
        }
        if ((flags & rx_faults) != 0) {
            dma_fault_ = flags & rx_faults;
        }
    }

    static void tx_interrupt() noexcept {
        const auto flags = Io::read32(tx_status);
        Io::write32(tx_clear, tx_flags);
        if ((flags & tx_faults) != 0) {
            dma_fault_ = flags & tx_faults;
        } else if ((flags & Port::tx_complete) != 0 && transmitting_) {
            Io::write32(cr3, USART_CR3_DMAR);
            Io::write32(cr1, listening() | USART_CR1_TCIE);
        }
    }

    static void usart_interrupt() noexcept {
        if ((Io::read32(cr1) & USART_CR1_TCIE) != 0 && (Io::read32(sr) & USART_SR_TC) != 0) {
            Io::write32(cr1, listening());
            transmitting_ = false;
        }
    }

  private:
    static constexpr auto ahb1 = RCC_BASE + offsetof(RCC_TypeDef, AHB1ENR);
    static constexpr auto sr = Port::base + offsetof(Usart, SR);
    static constexpr auto dr = Port::base + offsetof(Usart, DR);
    static constexpr auto cr1 = Port::base + offsetof(Usart, CR1);
    static constexpr auto cr3 = Port::base + offsetof(Usart, CR3);
    static constexpr auto rx_dma = Port::rx_dma, tx_dma = Port::tx_dma;
    static constexpr auto rx_status = Port::rx_status, rx_clear = Port::rx_clear;
    static constexpr auto tx_status = Port::tx_status, tx_clear = Port::tx_clear;
    static constexpr auto rx_faults = Port::rx_faults, tx_faults = Port::tx_faults;
    static constexpr auto rx_flags = Port::rx_flags, tx_flags = Port::tx_flags;
    static std::uint32_t listening() noexcept {
        return USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | oversampling_;
    }
    static constexpr auto dma_channel = Port::dma_channel | DMA_SxCR_MINC | DMA_SxCR_TCIE |
                                        DMA_SxCR_TEIE | DMA_SxCR_DMEIE;
    static constexpr std::uint32_t pclk = Port::pclk, ring_size = 512;

    inline static constinit Link link_{};
    inline static Parameters* parameters_{};
    inline static volatile std::uint8_t ring_[ring_size]{};
    inline static volatile std::uint32_t rx_laps_{}, dma_fault_{};
    inline static volatile bool transmitting_{};
    inline static std::uint32_t consumed_{};
    inline static std::size_t active_{}, requested_{};
    inline static std::uint32_t oversampling_{};
    inline static TimestampUs powered_at_{}, transmit_started_{};
    inline static bool last_aux_pages_{}, last_aux_parameters_{};
    inline static Error error_{Error::not_initialized};

    static const firmware::CrsfBaud& baud() noexcept { return firmware::crsf_baudrates[active_]; }
    static std::uint32_t divisor() noexcept { return (pclk + baud().rate / 2U) / baud().rate; }
    static DurationUs wire_time(const std::size_t size) noexcept {
        return Link::wire_time(size, pclk / divisor());
    }
    static bool fresh(const TimestampUs now, const TimestampUs sample,
                      const std::size_t size) noexcept {
        return now - sample + wire_time(size) < Link::freshness_us;
    }

    template <typename Pages, typename Due, typename Frame, typename Sent>
    static Error service_impl(TimestampUs now, const crsf::Channels& channels, const bool valid,
                              const TimestampUs sampled_at, Pages* const pages,
                              std::optional<bool> arm_switch,
                              Due due, Frame frame, Sent sent) noexcept {
        if (error_ != Error::none) {
            return error_;
        }
        if (dma_fault_ != 0) {
            return fail(Error::dma);
        }
        if (transmitting_ && now - transmit_started_ >= DurationUs{10'000}) {
            return fail(Error::timeout);
        }
        Receiver receiver;
        receive(now, receiver);
        if (error_ != Error::none) {
            return error_;
        }
        link_.telemetry.service(now, receiver);
        config().service(now);
        if (parameters_ != nullptr) {
            parameters_->service(now);
        }
        const auto status = Io::read32(sr);
        if ((status & (USART_SR_ORE | USART_SR_FE | USART_SR_NE)) != 0 &&
            (status & USART_SR_RXNE) == 0) {
            (void)Io::read32(dr);
        }
        now = TimestampUs{Io::now_us()};
        if (transmitting_) {
            return error_;
        }
        if (requested_ != active_) {
            (void)configure_link();
            return error_;
        }
        if (!valid || now - sampled_at >= Link::freshness_us ||
            now - powered_at_ < DurationUs{250'000}) {
            return error_;
        }
        if (link_.channels_due(now, baud().period_us)) {
            const auto size = crsf::channels_frame_size(arm_switch);
            if (fresh(now, sampled_at, size)) {
                link_.prepare_channels(channels, arm_switch);
                if (send(now, size)) {
                    link_.channels_sent(now);
                }
            }
            return error_;
        }
        if (link_.since_channels(now) < DurationUs{1'000}) {
            return error_;
        }
        const auto discovery_size = config().next_frame_size();
        const auto parameters_size = parameters_ != nullptr ? parameters_->next_frame_size() : 0;
        const bool use_parameters = parameters_size != 0 &&
                                    (discovery_size == 0 || !last_aux_parameters_);
        const auto config_size = use_parameters ? parameters_size : discovery_size;
        auto slot = pages != nullptr && (config_size == 0 || !last_aux_pages_)
                        ? due(*pages, now) : std::nullopt;
        const auto fits = [sampled_at](const TimestampUs at, const std::size_t size,
                                       const bool sends_switches) {
            // Only MultiSwitch frames contain sampled controls.
            return (!sends_switches || fresh(at, sampled_at, size)) &&
                   link_.since_channels(at) + wire_time(size) + DurationUs{300} < baud().period_us;
        };
#if CORETX_ELRS_BIND_MANAGER
        if (const auto size = link_.bind_frame_size(); size != 0 && fits(now, size, false)) {
            if (link_.prepare_bind_frame() == size) {
                now = TimestampUs{Io::now_us()};
                if (fits(now, size, false) && send(now, size)) link_.bind_frame_sent(now);
            }
            return error_;
        }
#endif
        if (slot && config_size != 0 && !fits(now, multiswitch::Frame{}.size(), true)) {
            slot.reset();
        }
        const auto size = slot ? multiswitch::Frame{}.size() : config_size;
        if (size == 0 || !fits(now, size, slot.has_value())) {
            return error_;
        }
        if (slot) {
            std::ranges::copy(frame(*pages, *slot), link_.frame.begin());
        } else {
            const auto prepared = use_parameters ? parameters_->next_frame(now, link_.frame)
                                                 : config().next_frame(now, link_.frame);
            if (prepared != size) {
                if (use_parameters) parameters_->defer_frame();
                else config().defer_frame();
                return error_;
            }
        }
        now = TimestampUs{Io::now_us()};
        if (!fits(now, size, slot.has_value()) || !send(now, size)) {
            if (!slot) {
                if (use_parameters) parameters_->defer_frame();
                else config().defer_frame();
            }
            return error_;
        }
        last_aux_pages_ = slot.has_value();
        if (slot) {
            sent(*pages, *slot, now);
        } else {
            last_aux_parameters_ = use_parameters;
        }
        return error_;
    }

    static bool configure_link() noexcept {
        Io::disable_irq(rx_irq);
        Io::write32(cr1, 0);
        Io::write32(cr3, 0);
        Io::write32(rx_dma + offsetof(Stream, CR), 0);
        if (!wait_for<Io>(rx_dma + offsetof(Stream, CR), DMA_SxCR_EN, 0) ||
            !wait_for<Io>(tx_dma + offsetof(Stream, CR), DMA_SxCR_EN, 0)) {
            (void)fail(Error::dma);
            return false;
        }
        Io::write32(rx_clear, rx_flags);
        Io::write32(tx_clear, tx_flags);
        for (const auto irq : {usart_irq, rx_irq, tx_irq}) {
            Io::clear_pending_irq(irq);
        }
        active_ = requested_;
        const auto uart = stm32::usart_baud(pclk, baud().rate);
        oversampling_ = uart.over8 ? USART_CR1_OVER8 : 0U;
        Io::write32(cr1, oversampling_);
        Io::write32(Port::base + offsetof(Usart, BRR), uart.brr());
        Io::write32(Port::base + offsetof(Usart, CR2), 0);
        (void)Io::read32(sr);
        (void)Io::read32(dr);
        rx_laps_ = 0;
        consumed_ = 0;
        dma_fault_ = 0;
        last_aux_pages_ = last_aux_parameters_ = false;
        link_.reset_stream();
        if (parameters_ != nullptr) parameters_->reset_stream();
        link_.reset_schedule();
        Io::write32(rx_dma + offsetof(Stream, PAR), dr);
        Io::write32(tx_dma + offsetof(Stream, PAR), dr);
        Io::write32(rx_dma + offsetof(Stream, FCR), 0);
        Io::write32(tx_dma + offsetof(Stream, FCR), 0);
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
            if (remaining != 0 && (Io::read32(rx_status) & Port::rx_complete) == 0 &&
                laps == rx_laps_) {
                return laps * ring_size + ring_size - remaining;
            }
        }
        dma_fault_ = dma_fault_ | 0x80000000U;
        return consumed_;
    }

    static void receive(const TimestampUs now, Receiver& receiver) noexcept {
        const auto head = produced();
        if (head - consumed_ >= ring_size) {
            (void)fail(Error::sequence);
            return;
        }
        for (std::size_t i = 0; i < crsf::CRSF_MAX_PACKET_LEN && consumed_ != head; ++i) {
            link_.telemetry.push_buffered(ring_[consumed_++ % ring_size], now, receiver);
        }
    }

    static bool send(const TimestampUs now, const std::size_t size) noexcept {
        transmit_started_ = now;
        transmitting_ = true;
        Io::write32(tx_clear, tx_flags);
        Io::write32(sr, ~std::uint32_t{USART_SR_TC});
        Io::write32(tx_dma + offsetof(Stream, M0AR),
                    reinterpret_cast<std::uintptr_t>(link_.frame.data()));
        Io::write32(tx_dma + offsetof(Stream, NDTR), size);
        Io::dma_barrier();
        Io::write32(tx_dma + offsetof(Stream, CR),
                    dma_channel | DMA_SxCR_DIR_0 | DMA_SxCR_PL | DMA_SxCR_EN);
        Io::write32(cr3, USART_CR3_DMAR | USART_CR3_DMAT);
        return true;
    }

    static Error fail(const Error error) noexcept {
        power_off();
        config().transport_lost();
        if (parameters_ != nullptr) parameters_->transport_lost();
        link_.telemetry = {};
        return error_ = error;
    }
};

} // namespace coretx::stm32f4
