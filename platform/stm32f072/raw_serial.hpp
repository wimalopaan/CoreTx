// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f072/peripherals.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace coretx::firmware::raw_serial {

inline constexpr std::uint32_t baud_rate = 300;

// Main-loop access must exclude both UART interrupts.
template <typename Io> class Uart {
    using Edge = stm32f072::ExtiTraits<Pin{GPIOA_BASE, 11}>;
    using Timer = stm32f072::TimerTraits<3>;
    static constexpr Pin tx_pin{GPIOA_BASE, 12};
    static constexpr auto counter = Timer::base + offsetof(TIM_TypeDef, CNT);
    static constexpr auto status = Timer::base + offsetof(TIM_TypeDef, SR);
    static constexpr auto interrupts = Timer::base + offsetof(TIM_TypeDef, DIER);
    static constexpr auto receive_compare = Timer::base + offsetof(TIM_TypeDef, CCR1);
    static constexpr auto transmit_compare = Timer::base + offsetof(TIM_TypeDef, CCR2);
    static constexpr auto exti_mask = EXTI_BASE + offsetof(EXTI_TypeDef, IMR);
    static constexpr auto exti_pending = EXTI_BASE + offsetof(EXTI_TypeDef, PR);
    static constexpr auto input = GPIOA_BASE + offsetof(GPIO_TypeDef, IDR);

  public:
    static constexpr unsigned timer_number = 3;
    static constexpr unsigned prescaler = 16;
    static constexpr unsigned bit_ticks = stm32f072::cpu_hz / prescaler / baud_rate;
    static_assert(stm32f072::cpu_hz % (prescaler * baud_rate) == 0);
    static_assert(bit_ticks >= 2 && bit_ticks < 32'768 && bit_ticks % 2 == 0);

    void initialize() noexcept {
        *this = {};
        namespace reg = stm32f072::registers;
        Io::write(reg::rcc_ahbenr, Io::read(reg::rcc_ahbenr) | RCC_AHBENR_GPIOAEN);
        (void)Io::read(reg::rcc_ahbenr);
        Io::write(reg::rcc_apb2enr, Io::read(reg::rcc_apb2enr) | RCC_APB2ENR_SYSCFGEN);
        (void)Io::read(reg::rcc_apb2enr);
        Io::write(Timer::enable_register, Io::read(Timer::enable_register) | Timer::enable_mask);
        (void)Io::read(Timer::enable_register);
        // Disconnect any USB pull-up left by an earlier peripheral configuration.
        constexpr std::uint32_t reset_mask = RCC_APB1RSTR_USBRST | Timer::reset_mask;
        Io::write(Timer::reset_register, Io::read(Timer::reset_register) | reset_mask);
        Io::write(Timer::reset_register, Io::read(Timer::reset_register) & ~reset_mask);
        drive<Io>(tx_pin, true);
        configure<Io>(tx_pin, false);
        configure_input<Io>({GPIOA_BASE, 11});
        constexpr auto speed = GPIOA_BASE + offsetof(GPIO_TypeDef, OSPEEDR);
        Io::write(speed, Io::read(speed) & ~((3U << 22U) | (3U << 24U)));
        Io::write(Edge::route_register,
                  (Io::read(Edge::route_register) & ~Edge::route_mask) | Edge::route);
        constexpr auto rising = EXTI_BASE + offsetof(EXTI_TypeDef, RTSR);
        constexpr auto falling = EXTI_BASE + offsetof(EXTI_TypeDef, FTSR);
        constexpr auto events = EXTI_BASE + offsetof(EXTI_TypeDef, EMR);
        Io::write(rising, Io::read(rising) & ~Edge::line);
        Io::write(falling, Io::read(falling) | Edge::line);
        Io::write(events, Io::read(events) & ~Edge::line);
        Io::write(interrupts, 0);
        Io::write(Timer::base + offsetof(TIM_TypeDef, PSC), prescaler - 1);
        Io::write(Timer::base + offsetof(TIM_TypeDef, ARR), 0xFFFF);
        Io::write(Timer::base + offsetof(TIM_TypeDef, EGR), TIM_EGR_UG);
        Io::write(status, 0);
        Io::write(counter, 0);
        Io::write(Timer::base + offsetof(TIM_TypeDef, CR1), TIM_CR1_CEN);
        arm_receive();
        for (const auto irq : {Edge::irq, Timer::irq}) {
            const auto priority =
                NVIC_BASE + offsetof(NVIC_Type, IP) + (static_cast<unsigned>(irq) / 4U) * 4U;
            const auto shift = (static_cast<unsigned>(irq) % 4U) * 8U;
            Io::write(priority, (Io::read(priority) & ~(0xFFU << shift)) |
                                    ((2U << (8U - __NVIC_PRIO_BITS)) << shift));
        }
        constexpr auto irq_mask = (1U << Edge::irq) | (1U << Timer::irq);
        Io::write(NVIC_BASE + offsetof(NVIC_Type, ICPR), irq_mask);
        Io::write(NVIC_BASE + offsetof(NVIC_Type, ISER), irq_mask);
    }

    void edge_interrupt() noexcept {
        if ((Io::read(exti_pending) & Io::read(exti_mask) & Edge::line) == 0)
            return;
        const auto start = Io::read(counter);
        Io::write(exti_pending, Edge::line);
        if ((Io::read(input) & Edge::line) != 0)
            return;
        Io::write(exti_mask, Io::read(exti_mask) & ~Edge::line);
        rx_state_ = RxState::start;
        Io::write(receive_compare, static_cast<std::uint16_t>(start + bit_ticks / 2));
        Io::write(status, ~std::uint32_t{TIM_SR_CC1IF});
        Io::write(interrupts, Io::read(interrupts) | TIM_DIER_CC1IE);
    }

    void timer_interrupt() noexcept {
        const auto pending = Io::read(status) & Io::read(interrupts);
        if ((pending & TIM_SR_CC1IF) != 0) {
            Io::write(status, ~std::uint32_t{TIM_SR_CC1IF});
            if (late(receive_compare))
                fail_receive();
            else
                receive_bit((Io::read(input) & Edge::line) != 0);
        }
        if ((pending & TIM_SR_CC2IF) != 0) {
            Io::write(status, ~std::uint32_t{TIM_SR_CC2IF});
            if (late(transmit_compare)) {
                tx_ = {};
                tx_bits_ = 0;
                drive<Io>(tx_pin, true);
                Io::write(interrupts, Io::read(interrupts) & ~std::uint32_t{TIM_DIER_CC2IE});
                fail_receive();
            } else if (transmit_bit()) {
                Io::write(transmit_compare,
                          static_cast<std::uint16_t>(Io::read(transmit_compare) + bit_ticks));
            } else {
                Io::write(interrupts, Io::read(interrupts) & ~std::uint32_t{TIM_DIER_CC2IE});
            }
        }
    }

    [[nodiscard]] std::size_t read(const std::span<std::uint8_t> bytes) noexcept {
        std::size_t count{};
        while ((count < bytes.size()) && rx_.pop(bytes[count]))
            ++count;
        return count;
    }
    [[nodiscard]] std::size_t write(const std::span<const std::uint8_t> bytes) noexcept {
        std::size_t count{};
        while ((count < bytes.size()) && tx_.push(bytes[count]))
            ++count;
        if ((Io::read(interrupts) & TIM_DIER_CC2IE) == 0 && transmit_bit()) {
            Io::write(transmit_compare, static_cast<std::uint16_t>(Io::read(counter) + bit_ticks));
            Io::write(status, ~std::uint32_t{TIM_SR_CC2IF});
            Io::write(interrupts, Io::read(interrupts) | TIM_DIER_CC2IE);
        }
        return count;
    }
    [[nodiscard]] bool take_error() noexcept {
        if (!error_)
            return false;
        rx_ = {};
        error_ = false;
        arm_receive();
        return true;
    }

  private:
    struct Queue {
        std::array<std::uint8_t, 64> bytes{};
        unsigned head{}, tail{};

        [[nodiscard]] bool push(const std::uint8_t byte) noexcept {
            const auto next = (head + 1U) % bytes.size();
            if (next == tail)
                return false;
            bytes[head] = byte;
            head = static_cast<unsigned>(next);
            return true;
        }
        [[nodiscard]] bool pop(std::uint8_t &byte) noexcept {
            if (head == tail)
                return false;
            byte = bytes[tail];
            tail = (tail + 1U) % static_cast<unsigned>(bytes.size());
            return true;
        }
    };
    enum class RxState : std::uint8_t { idle, start, data, stop };

    [[nodiscard]] bool late(const std::uintptr_t compare) const noexcept {
        return static_cast<std::uint16_t>(Io::read(counter) - Io::read(compare)) >= bit_ticks / 2;
    }

    void arm_receive() noexcept {
        rx_state_ = RxState::idle;
        Io::write(interrupts, Io::read(interrupts) & ~std::uint32_t{TIM_DIER_CC1IE});
        // EXTI12 may hold an i6S touch pulse; acknowledge only our RX line.
        Io::write(exti_pending, Edge::line);
        Io::write(exti_mask, (Io::read(exti_mask) & ~Edge::line) | (error_ ? 0U : Edge::line));
    }

    void fail_receive() noexcept {
        error_ = true;
        arm_receive();
    }

    void receive_bit(const bool level) noexcept {
        switch (rx_state_) {
        case RxState::idle:
            return;
        case RxState::start:
            if (level) {
                arm_receive();
                return;
            }
            rx_state_ = RxState::data;
            rx_bits_ = rx_byte_ = 0;
            break;
        case RxState::data:
            if (level)
                rx_byte_ |= static_cast<std::uint8_t>(1U << rx_bits_);
            if (++rx_bits_ == 8)
                rx_state_ = RxState::stop;
            break;
        case RxState::stop:
            if (!level || !rx_.push(rx_byte_))
                error_ = true;
            arm_receive();
            return;
        }
        Io::write(receive_compare,
                  static_cast<std::uint16_t>(Io::read(receive_compare) + bit_ticks));
    }

    [[nodiscard]] bool transmit_bit() noexcept {
        if (tx_bits_ == 0) {
            std::uint8_t byte{};
            if (!tx_.pop(byte))
                return false;
            tx_word_ = static_cast<std::uint16_t>(0x200U | (unsigned{byte} << 1U));
            tx_bits_ = 10;
        }
        drive<Io>(tx_pin, (tx_word_ & 1U) != 0);
        tx_word_ >>= 1U;
        --tx_bits_;
        return true;
    }

    Queue rx_{}, tx_{};
    RxState rx_state_{RxState::idle};
    unsigned rx_bits_{}, tx_bits_{};
    std::uint16_t tx_word_{};
    std::uint8_t rx_byte_{};
    bool error_{};
};

[[nodiscard]] bool initialize() noexcept;
inline void service() noexcept {}

struct Link {
    // Unlike CDC, a three-wire UART has no host-presence signal.
    [[nodiscard]] static bool connected() noexcept { return true; }
    [[nodiscard]] static bool take_error() noexcept;
    [[nodiscard]] static std::size_t read(std::uint8_t *bytes, std::size_t size) noexcept;
    [[nodiscard]] static std::size_t write(const std::uint8_t *bytes, std::size_t size) noexcept;
};

} // namespace coretx::firmware::raw_serial
