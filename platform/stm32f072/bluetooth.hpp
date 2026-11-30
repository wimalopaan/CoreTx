// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f072/peripherals.hpp"

#include <span>

namespace coretx::firmware {

enum class BluetoothError : std::uint8_t {
    none,
    not_initialized,
    invalid_baud,
    ready,
    uart,
    dma,
    receive_overrun,
    sequence,
    timeout
};

// Instance storage must remain at a fixed address until stop(). No interrupts are required.
template <typename Io, typename Assignment> class BluetoothUart {
    using Uart = stm32f072::UartTraits<Assignment::bluetooth.peripheral>;
    using Rx = stm32f072::DmaTraits<Assignment::bluetooth_rx_dma>;
    using Tx = stm32f072::DmaTraits<Assignment::bluetooth_tx_dma>;
    static constexpr auto tx = Assignment::bluetooth.tx;
    static constexpr auto rx = Assignment::bluetooth.rx;
    static_assert(Assignment::bluetooth_rx_dma == Uart::rx_dma &&
                  Assignment::bluetooth_tx_dma == Uart::tx_dma);
    static_assert(Uart::alternate(tx, true) != stm32f072::invalid_af &&
                  Uart::alternate(rx, false) != stm32f072::invalid_af);
    static constexpr auto cr1 = Uart::base + offsetof(USART_TypeDef, CR1);
    static constexpr auto cr2 = Uart::base + offsetof(USART_TypeDef, CR2);
    static constexpr auto cr3 = Uart::base + offsetof(USART_TypeDef, CR3);
    static constexpr auto brr = Uart::base + offsetof(USART_TypeDef, BRR);
    static constexpr auto isr = Uart::base + offsetof(USART_TypeDef, ISR);
    static constexpr auto icr = Uart::base + offsetof(USART_TypeDef, ICR);
    static constexpr auto rdr = Uart::base + offsetof(USART_TypeDef, RDR);
    static constexpr auto tdr = Uart::base + offsetof(USART_TypeDef, TDR);
    static constexpr auto boundaries = Rx::half | Rx::complete;
    static constexpr std::uint32_t uart_errors =
        USART_ISR_PE | USART_ISR_FE | USART_ISR_NE | USART_ISR_ORE;

  public:
    static constexpr std::size_t receive_buffer_size = 128;
    static constexpr std::size_t transmit_buffer_size = 256;
    static constexpr DurationUs ready_timeout_us{10'000};

    constexpr BluetoothUart() noexcept = default;
    BluetoothUart(const BluetoothUart &) = delete;
    BluetoothUart &operator=(const BluetoothUart &) = delete;
    BluetoothUart(BluetoothUart &&) = delete;
    BluetoothUart &operator=(BluetoothUart &&) = delete;

    [[nodiscard]] constexpr bool initialize(const std::uint32_t baud,
                                            const TimestampUs now) noexcept {
        stop();
        if (baud < (stm32f072::cpu_hz + 65'534U) / 65'535U || baud > stm32f072::cpu_hz / 16U)
            return fail(BluetoothError::invalid_baud);
        const auto ticks = (stm32f072::cpu_hz + baud / 2U) / baud;
        if (ticks < 16U || ticks > 65'535U)
            return fail(BluetoothError::invalid_baud);
        ticks_ = ticks;
        namespace reg = stm32f072::registers;
        Io::write(reg::rcc_ahbenr,
                  Io::read(reg::rcc_ahbenr) | gpio_clock(tx) | gpio_clock(rx) | RCC_AHBENR_DMA1EN);
        (void)Io::read(reg::rcc_ahbenr);
        Io::write(Uart::enable_register, Io::read(Uart::enable_register) | Uart::enable_mask);
        (void)Io::read(Uart::enable_register);
        Io::write(reg::rcc_apb2enr, Io::read(reg::rcc_apb2enr) | RCC_APB2ENR_SYSCFGEN);
        (void)Io::read(reg::rcc_apb2enr);
        constexpr auto mapping = SYSCFG_BASE + offsetof(SYSCFG_TypeDef, CFGR1);
        Io::write(mapping, (Io::read(mapping) & ~Uart::dma_clear) | Uart::dma_set);
        constexpr auto clock = RCC_BASE + offsetof(RCC_TypeDef, CFGR3);
        Io::write(clock, Io::read(clock) & ~Uart::clock_mask);
        configure_alternate<Io>(tx, Uart::alternate(tx, true), true);
        configure_alternate<Io>(rx, Uart::alternate(rx, false), true);
        Io::write(Tx::ccr, 0);
        Io::write(Rx::ccr, 0);
        Io::write(cr1, 0);
        Io::write(cr3, 0);
        Io::write(Uart::reset_register, Io::read(Uart::reset_register) | Uart::reset_mask);
        Io::write(Uart::reset_register, Io::read(Uart::reset_register) & ~Uart::reset_mask);
        Io::write(brr, ticks);
        Io::write(cr2, 0);
        Io::write(cr3, USART_CR3_DMAR | USART_CR3_DMAT);
        Io::write(icr, uart_errors | USART_ICR_TCCF | USART_ICR_IDLECF);
        Io::write(Rx::ifcr, Rx::clear | Tx::clear);
        Io::write(Rx::cpar, rdr);
        Io::write_address(Rx::cmar, receive_buffer_.data());
        Io::write(Rx::cndtr, static_cast<std::uint32_t>(receive_buffer_size));
        Io::write(Tx::cpar, tdr);
        Io::barrier();
        Io::write(Rx::ccr, DMA_CCR_MINC | DMA_CCR_CIRC | DMA_CCR_EN);
        Io::write(cr1, USART_CR1_UE | USART_CR1_TE | USART_CR1_RE);
        started_ = now;
        observed_ = now;
        initialized_ = true;
        error_ = BluetoothError::none;
        return true;
    }

    constexpr void stop() noexcept {
        if (initialized_) {
            Io::write(cr3, 0);
            Io::write(Tx::ccr, 0);
            Io::write(Rx::ccr, 0);
            Io::write(cr1, 0);
            Io::write(Rx::ifcr, Rx::clear | Tx::clear);
            configure<Io>(tx, true);
            configure<Io>(rx, true);
        }
        initialized_ = false;
        ready_ = false;
        receive_head_ = 0;
        receive_tail_ = 0;
        receive_size_ = 0;
        transmit_tail_ = 0;
        transmit_size_ = 0;
        active_size_ = 0;
        error_ = BluetoothError::not_initialized;
    }

    // Service/read within one ring's wire time while receiving (11.12 ms at 115200 baud).
    // Ambiguous full DMA laps are reported, never parsed.
    [[nodiscard]] constexpr bool service(const TimestampUs now) noexcept {
        if (error_ != BluetoothError::none)
            return false;
        if (!observe_receive(now))
            return false;
        const auto flags = Io::read(isr);
        constexpr auto acknowledged = USART_ISR_TEACK | USART_ISR_REACK;
        if ((flags & acknowledged) != acknowledged) {
            if (ready_ || now - started_ >= ready_timeout_us)
                return fail(BluetoothError::ready);
            return true;
        }
        ready_ = true;
        if (active_size_ != 0) {
            if ((Io::read(Tx::isr) & Tx::complete) != 0 && (flags & USART_ISR_TC) != 0) {
                Io::write(Tx::ccr, 0);
                Io::write(Tx::ifcr, Tx::clear);
                transmit_tail_ = (transmit_tail_ + active_size_) % transmit_buffer_size;
                transmit_size_ -= active_size_;
                active_size_ = 0;
            } else if (now - transmitted_ >= transmit_timeout_) {
                return fail(BluetoothError::timeout);
            }
        }
        if (active_size_ == 0 && transmit_size_ != 0) {
            const auto contiguous = transmit_buffer_size - transmit_tail_;
            active_size_ = transmit_size_ < contiguous ? transmit_size_ : contiguous;
            Io::write(Tx::ifcr, Tx::clear);
            Io::write(icr, USART_ICR_TCCF);
            Io::write_address(Tx::cmar, transmit_buffer_.data() + transmit_tail_);
            Io::write(Tx::cndtr, static_cast<std::uint32_t>(active_size_));
            Io::barrier();
            Io::write(Tx::ccr, DMA_CCR_MINC | DMA_CCR_DIR | DMA_CCR_EN);
            transmitted_ = now;
            transmit_timeout_ =
                DurationUs{static_cast<std::uint32_t>(active_size_) * ticks_ * 10U / 48U +
                           ready_timeout_us.count()};
        }
        return true;
    }

    [[nodiscard]] constexpr bool read(std::uint8_t &byte) noexcept {
        if (error_ != BluetoothError::none || !observe_receive(Io::now_us()) || receive_size_ == 0)
            return false;
        Io::barrier();
        const auto value = Io::read8(receive_buffer_.data() + receive_tail_);
        // Validate again before publishing a byte DMA might have overwritten during the copy.
        if (!observe_receive(Io::now_us()))
            return false;
        receive_tail_ = (receive_tail_ + 1U) % receive_buffer_size;
        --receive_size_;
        byte = value;
        return true;
    }

    // All-or-nothing enqueue; false with error()==none means retryable backpressure.
    [[nodiscard]] constexpr bool write(const std::span<const std::uint8_t> bytes) noexcept {
        if (error_ != BluetoothError::none || bytes.size() > transmit_buffer_size - transmit_size_)
            return false;
        for (std::size_t i = 0; i < bytes.size(); ++i)
            transmit_buffer_[(transmit_tail_ + transmit_size_ + i) % transmit_buffer_size] =
                bytes[i];
        transmit_size_ += bytes.size();
        return true;
    }

    [[nodiscard]] constexpr BluetoothError error() const noexcept { return error_; }

  private:
    [[nodiscard]] constexpr bool observe_receive(const TimestampUs now) noexcept {
        const auto uart = Io::read(isr) & uart_errors;
        if (uart != 0) {
            Io::write(icr, uart);
            return fail(BluetoothError::uart);
        }
        std::uint32_t flags{}, remaining{};
        bool stable{};
        // A boundary can occur between sampling ISR and CNDTR; retry once, never spin.
        for (unsigned attempt = 0; attempt < 2; ++attempt) {
            flags = Io::read(Rx::isr);
            remaining = Io::read(Rx::cndtr);
            const auto after = Io::read(Rx::isr);
            if (((flags | after) & (Rx::error | Tx::error)) != 0)
                return fail(BluetoothError::dma);
            if ((flags & boundaries) == (after & boundaries)) {
                stable = true;
                break;
            }
        }
        if (!stable || remaining > receive_buffer_size)
            return fail(BluetoothError::sequence);
        const auto head = (receive_buffer_size - remaining) % receive_buffer_size;
        const auto produced = (head + receive_buffer_size - receive_head_) % receive_buffer_size;
        const DurationUs wrap_us{static_cast<std::uint32_t>(receive_buffer_size) * ticks_ * 10U /
                                 48U};
        if (((flags & boundaries) == boundaries && now - observed_ >= wrap_us) ||
            ((flags & Rx::complete) != 0 && head >= receive_head_) ||
            produced >= receive_buffer_size - receive_size_)
            return fail(BluetoothError::receive_overrun);
        // Clear only sampled flags, preserving boundaries crossed after the snapshot.
        if ((flags & boundaries) != 0)
            Io::write(Rx::ifcr, flags & boundaries);
        if (Io::now_us() - now >= wrap_us)
            return fail(BluetoothError::receive_overrun);
        receive_head_ = head;
        receive_size_ += produced;
        observed_ = now;
        return true;
    }

    constexpr bool fail(const BluetoothError error) noexcept {
        stop();
        error_ = error;
        return false;
    }

    std::array<std::uint8_t, receive_buffer_size> receive_buffer_{};
    std::array<std::uint8_t, transmit_buffer_size> transmit_buffer_{};
    std::size_t receive_head_{}, receive_tail_{}, receive_size_{};
    std::size_t transmit_tail_{}, transmit_size_{}, active_size_{};
    TimestampUs started_{}, observed_{}, transmitted_{};
    DurationUs transmit_timeout_{};
    std::uint32_t ticks_{};
    BluetoothError error_{BluetoothError::not_initialized};
    bool initialized_{}, ready_{};
};

} // namespace coretx::firmware
