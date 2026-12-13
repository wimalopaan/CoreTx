// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/crsf_link.hpp"
#include "coretx/radio/multiswitch.hpp"
#include "platform/stm32f2/gpio.hpp"

#include <atomic>

namespace coretx::stm32f2 {

template <typename Io, typename Assignment, typename Client> class Crsf {
    using Error = firmware::CrsfError;
    using Link = firmware::CrsfLink<Client>;
    using ByteIndex = std::uint8_t;
    inline static constexpr auto direction = Assignment::direction;
    inline static constexpr auto tx = Assignment::tx;
    inline static constexpr auto rx = Assignment::rx;

  public:
    static void power_off() noexcept {
        using namespace stm32f2;
        Io::write32(irq_disable, irq_mask);
        if ((Io::read32(clock_enable) & clock_mask) != 0) {
            Io::write32(cr1, 0);
        }
        Io::write32(irq_clear, irq_mask);
        drive<Io>(direction, false);
        drive<Io>(Assignment::power, !Assignment::active_high);
        for (const auto pin : {tx, rx}) {
            mode<Io>(pin, GPIO_MODER_MODER0_Msk);
        }
        transmitting_ = false;
        error_ = Error::not_initialized;
    }

    static void set_power_inverted(bool) noexcept {} // Fixed bay polarity.

    static void initialize(const TimestampUs now) noexcept {
        using namespace stm32f2;
        modify<Io>(clock_enable, 0, clock_mask);
        static_cast<void>(Io::read32(clock_enable));
        power_off();
        link_.config.close();
        link_.telemetry = {};
        requested_ = active_ = firmware::crsf_default_baudrate_index;
        powered_at_ = now;
        configure(now);
        for (const auto pin : {tx, rx}) {
            const auto shift = pin.number * 4U;
            constexpr auto usart_alternate_function = 7U;
            modify<Io>(gpio(pin) + registers::gpio_afrl, GPIO_AFRL_AFSEL0 << shift,
                       usart_alternate_function << shift);
            modify<Io>(gpio(pin) + registers::gpio_pupdr, GPIO_PUPDR_PUPD0 << (pin.number * 2U), 0);
            mode<Io>(pin, GPIO_MODER_MODER0_1);
        }
        output<Io>(direction, false);
        drive<Io>(Assignment::power, Assignment::active_high);
        error_ = Error::none;
    }

    static bool set_baud(const std::size_t index, TimestampUs) noexcept {
        if (error_ != Error::none || index >= firmware::crsf_selectable_baudrates) {
            if (error_ == Error::none) {
                static_cast<void>(fail(Error::sequence));
            }
            return false;
        }
        requested_ = index;
        return true;
    }

    static Error service(TimestampUs now, const coretx::crsf::Channels& channels, const bool valid,
                         const TimestampUs sampled_at, coretx::multiswitch::Pages*) noexcept {
        if (error_ != Error::none) {
            return error_;
        }
        if (transmitting_ && now - transmit_started_ >= DurationUs{10'000}) {
            return fail(Error::timeout);
        }
        link_.service(now);
        receive(now);
        now = TimestampUs{Io::now_us()};
        if (transmitting_) {
            return error_;
        }
        if (requested_ != active_) {
            configure(now);
            return error_;
        }
        if (!valid || now - sampled_at >= Link::freshness_us ||
            now - powered_at_ < DurationUs{250'000} || now - received_at_ < DurationUs{300}) {
            return error_;
        }
        const auto elapsed = link_.since_channels(now);
        const auto period = baud().period_us;
        if (link_.channels_due(now, period)) {
            link_.prepare_channels(channels);
            if (send(now, crsf::ChannelsFrame{}.size())) {
                link_.channels_sent(now);
            }
        } else if (elapsed >= DurationUs{1'000}) {
            const auto size = link_.config.next_frame_size();
            const auto wire_us = Link::wire_time(size, actual_baud()).count();
            if (size != 0 && elapsed.count() + wire_us + 300U < period.count()) {
                const auto count = link_.config.next_frame(now, link_.frame);
                if (count != 0) {
                    const auto ready = TimestampUs{Io::now_us()};
                    if ((ready - sampled_at) >= Link::freshness_us ||
                        link_.since_channels(ready).count() + wire_us + 300U >= period.count() ||
                        !send(ready, count)) {
                        link_.config.defer_frame();
                    }
                }
            }
        }
        return error_;
    }

    // USART2 owns the transmit-to-receive turnaround even during LCD or storage work.
    static void interrupt() noexcept {
        const auto flags = Io::read32(sr);
        const auto control = Io::read32(cr1);
        if ((flags & (rx_ready | rx_errors)) != 0) {
            const auto byte = static_cast<std::uint8_t>(Io::read32(dr));
            const auto head = rx_head_;
            const auto next = static_cast<ByteIndex>(head + 1U);
            if ((flags & rx_errors) != 0 || next == rx_tail_) {
                rx_lost_ = rx_lost_ + 1U;
            } else {
                receive_[head] = byte;
                rx_head_ = next;
            }
        }
        if ((control & tx_empty_irq) != 0 && (flags & tx_empty) != 0) {
            std::atomic_signal_fence(std::memory_order_acquire);
            Io::write32(dr, link_.frame[tx_position_++]);
            if (tx_position_ == tx_size_) {
                Io::write32(cr1, enabled | tx_complete_irq);
            }
        } else if ((control & tx_complete_irq) != 0 && (flags & tx_complete) != 0) {
            drive<Io>(direction, false);
            Io::write32(cr1, listening);
            transmitting_ = false;
        }
    }

    [[nodiscard]] static Error error() noexcept { return error_; }
    [[nodiscard]] static Client& config() noexcept { return link_.config; }
    [[nodiscard]] static const crsf::Telemetry& telemetry() noexcept { return link_.telemetry; }

  private:
    inline static constexpr auto sr = USART2_BASE + offsetof(USART_TypeDef, SR);
    inline static constexpr auto dr = USART2_BASE + offsetof(USART_TypeDef, DR);
    inline static constexpr auto brr = USART2_BASE + offsetof(USART_TypeDef, BRR);
    inline static constexpr auto cr1 = USART2_BASE + offsetof(USART_TypeDef, CR1);
    inline static constexpr auto cr2 = USART2_BASE + offsetof(USART_TypeDef, CR2);
    inline static constexpr auto cr3 = USART2_BASE + offsetof(USART_TypeDef, CR3);
    inline static constexpr auto clock_enable = registers::rcc_apb1enr;
    inline static constexpr std::uint32_t clock_mask = RCC_APB1ENR_USART2EN;
    inline static constexpr auto irq_word_offset = (USART2_IRQn / 32U) * sizeof(std::uint32_t);
    inline static constexpr std::uintptr_t irq_enable = NVIC_BASE + offsetof(NVIC_Type, ISER) + irq_word_offset;
    inline static constexpr std::uintptr_t irq_disable = NVIC_BASE + offsetof(NVIC_Type, ICER) + irq_word_offset;
    inline static constexpr std::uintptr_t irq_clear = NVIC_BASE + offsetof(NVIC_Type, ICPR) + irq_word_offset;
    inline static constexpr std::uint32_t irq_mask = 1U << (USART2_IRQn % 32U);
    inline static constexpr std::uint32_t rx_ready = USART_SR_RXNE;
    inline static constexpr std::uint32_t rx_errors = USART_SR_PE | USART_SR_FE | USART_SR_NE | USART_SR_ORE;
    inline static constexpr std::uint32_t tx_complete = USART_SR_TC, tx_empty = USART_SR_TXE;
    inline static constexpr std::uint32_t tx_complete_irq = USART_CR1_TCIE, tx_empty_irq = USART_CR1_TXEIE;
    inline static constexpr std::uint32_t enabled = USART_CR1_UE | USART_CR1_TE;
    inline static constexpr std::uint32_t listening = enabled | USART_CR1_RE | USART_CR1_RXNEIE;
    inline static constexpr std::uint32_t pclk = 16'000'000U;

    inline static constinit Link link_{};
    inline static volatile std::uint8_t receive_[256]{};
    inline static volatile ByteIndex rx_head_{}, rx_tail_{};
    inline static volatile std::uint32_t rx_lost_{};
    inline static volatile bool transmitting_{};
    inline static std::size_t tx_position_{}, tx_size_{}, active_{}, requested_{};
    inline static std::uint32_t seen_lost_{};
    inline static TimestampUs powered_at_{}, received_at_{}, transmit_started_{};
    inline static Error error_{Error::not_initialized};

    static constexpr const firmware::CrsfBaud& baud() noexcept {
        return firmware::crsf_baudrates[active_];
    }
    static constexpr std::uint32_t divisor() noexcept {
        return (pclk + baud().rate / 2U) / baud().rate;
    }
    static constexpr std::uint32_t actual_baud() noexcept { return pclk / divisor(); }

    static void configure(const TimestampUs now) noexcept {
        Io::write32(irq_disable, irq_mask);
        Io::write32(cr1, 0);
        Io::write32(cr2, 0);
        Io::write32(cr3, 0);
        active_ = requested_;
        Io::write32(brr, divisor()); // 16x oversampling; selected rates require BRR >= 16.
        (void)Io::read32(sr);
        (void)Io::read32(dr);
        rx_tail_ = rx_head_;
        seen_lost_ = rx_lost_;
        link_.reset_stream();
        link_.reset_schedule();
        received_at_ = now;
        Io::write32(irq_clear, irq_mask);
        Io::write32(cr1, listening);
        Io::write32(irq_enable, irq_mask);
    }

    static void receive(const TimestampUs now) noexcept {
        const auto lost = rx_lost_;
        if (lost != seen_lost_) {
            rx_tail_ = rx_head_;
            seen_lost_ = lost;
            received_at_ = now;
            link_.reset_stream();
            return;
        }
        const auto head = rx_head_;
        for (std::size_t i = 0; i < coretx::crsf::CRSF_MAX_PACKET_LEN && rx_tail_ != head; ++i) {
            const auto tail = rx_tail_;
            const auto byte = receive_[tail];
            rx_tail_ = static_cast<ByteIndex>(tail + 1U);
            link_.receive(byte, now);
            received_at_ = now;
        }
    }

    static bool send(const TimestampUs now, const std::size_t size) noexcept {
        Io::write32(irq_disable, irq_mask);
        if (rx_head_ != rx_tail_ || (Io::read32(sr) & (rx_ready | rx_errors)) != 0) {
            Io::write32(irq_enable, irq_mask);
            return false;
        }
        tx_position_ = 0;
        tx_size_ = size;
        transmit_started_ = now;
        transmitting_ = true;
        Io::write32(cr1, enabled);
        drive<Io>(direction, true);
        std::atomic_signal_fence(std::memory_order_release);
        Io::write32(cr1, enabled | tx_empty_irq);
        Io::write32(irq_enable, irq_mask);
        return true;
    }

    static Error fail(const Error error) noexcept {
        power_off();
        link_.config.close();
        link_.telemetry = {};
        return error_ = error;
    }
};

} // namespace coretx::stm32f2
