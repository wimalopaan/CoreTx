// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/crsf_link.hpp"
#include "coretx/radio/multiswitch.hpp"
#include "platform/stm32f072/clock.hpp"
#include "platform/stm32f072/radio/radio_gpio.hpp"

#include <optional>

namespace coretx::firmware {

namespace crsf_uart {
inline constexpr std::uint32_t normal_oversampling = 16;
inline constexpr std::uint32_t over8_fraction_mask = USART_BRR_DIV_FRACTION >> 1;
inline constexpr std::uint32_t bits_per_byte = 10; // 8N1: start + 8 data + stop.
inline constexpr auto receive_error_window = 1'000'000_us;
inline constexpr std::uint32_t microseconds_per_second = receive_error_window.count();
} // namespace crsf_uart

template <typename Assignment> struct CrsfRegisters {
    using Uart = stm32f072::UartTraits<Assignment::crsf.peripheral>;
    using Rx = stm32f072::DmaTraits<Assignment::crsf_rx_dma>;
    using Tx = stm32f072::DmaTraits<Assignment::crsf_tx_dma>;
    static_assert((Assignment::crsf_rx_dma == Uart::rx_dma) &&
                      (Assignment::crsf_tx_dma == Uart::tx_dma),
                  "Invalid UART DMA channels");
    static constexpr auto uart_base = Uart::base;
    static constexpr auto cr1 = Uart::cr1;
    static constexpr auto cr2 = Uart::cr2;
    static constexpr auto cr3 = Uart::cr3;
    static constexpr auto brr = Uart::brr;
    static constexpr auto isr = Uart::isr;
    static constexpr auto icr = Uart::icr;
    static constexpr auto rdr = Uart::rdr;
    static constexpr auto tdr = Uart::tdr;
    static constexpr auto dma_isr = Rx::isr;
    static constexpr auto dma_ifcr = Rx::ifcr;
    static constexpr auto rx_dma_base = Rx::base;
    static constexpr auto tx_dma_base = Tx::base;
    static constexpr auto rx_ccr = Rx::ccr;
    static constexpr auto rx_cndtr = Rx::cndtr;
    static constexpr auto rx_cpar = Rx::cpar;
    static constexpr auto rx_cmar = Rx::cmar;
    static constexpr auto tx_ccr = Tx::ccr;
    static constexpr auto tx_cndtr = Tx::cndtr;
    static constexpr auto tx_cpar = Tx::cpar;
    static constexpr auto tx_cmar = Tx::cmar;
    static constexpr auto rx_error = Rx::error;
    static constexpr auto tx_error = Tx::error;
    static constexpr auto rx_half = Rx::half;
    static constexpr auto rx_complete = Rx::complete;
    static constexpr auto tx_complete = Tx::complete;
    static constexpr auto clear_rx = Rx::clear;
    static constexpr auto clear_tx = Tx::clear;
    static constexpr auto clear_rx_boundaries = Rx::half | Rx::complete;
};

namespace detail {

// Client is the CRSF parameter client (crsf::config::BasicClient) with the board's table limits.
template <typename Io, typename Assignment, typename Client>
class CrsfState : CrsfRegisters<Assignment> {
    using Registers = CrsfRegisters<Assignment>;
    using Uart = typename Registers::Uart;
    using Rx = typename Registers::Rx;
    using Tx = typename Registers::Tx;
    static constexpr auto tx = Assignment::crsf.tx;
    static constexpr auto rx = Assignment::crsf.rx;
    static_assert((Uart::alternate(tx, true) != stm32f072::invalid_af) &&
                      (Uart::alternate(rx, false) != stm32f072::invalid_af),
                  "Invalid UART pins");

  public:
    inline static constexpr DurationUs timeout_us{10'000};
    inline static constexpr auto freshness_us = CrsfLink<Client>::freshness_us;
    inline static constexpr std::size_t receive_buffer_size = 256;
    inline static constexpr std::size_t receive_budget = coretx::crsf::CRSF_MAX_PACKET_LEN;
    constexpr void set_power_inverted(const bool inverted) noexcept { power_inverted_ = inverted; }
    constexpr void power_off() noexcept {
#if CORETX_ELRS_BIND_MANAGER
        link_.bind_transport_lost();
#endif
        external_module_off<Io, Assignment>(power_inverted_);
        if (initialized_) {
            stop();
            // Disconnect digital drivers and pull-ups to avoid back-powering the module.
            configure<Io>(tx, true);
            configure<Io>(rx, true);
        }
        powered_ = false;
        initialized_ = false;
        error_ = CrsfError::not_initialized;
    }
    constexpr void initialize(const TimestampUs now) noexcept {
        power_off();
        // Do not create a full transport/configuration temporary on the 2 KiB stack.
        link_.config.close();
        link_.telemetry = {};
        link_.frame.fill(0);
        active_ = crsf_default_baudrate_index;
        requested_ = crsf_default_baudrate_index;
        frames_ = 0;
        receive_errors_ = 0;
        error_window_count_ = 0;
        receive_errors_per_second_ = 0;
        receive_overruns_ = 0;
        configuration_frame_ = false;
        last_aux_multiswitch_ = false;
        transmit_size_ = 0;
        error_window_started_ = now;
        Io::write(stm32f072::Rcc::ahbenr, Io::read(stm32f072::Rcc::ahbenr) | gpio_clock(tx) |
                                              gpio_clock(rx) | RCC_AHBENR_DMA1EN);
        (void)Io::read(stm32f072::Rcc::ahbenr);
        Io::write(Uart::enable_register, Io::read(Uart::enable_register) | Uart::enable_mask);
        (void)Io::read(Uart::enable_register);
        Io::write(stm32f072::Rcc::apb2enr,
                  Io::read(stm32f072::Rcc::apb2enr) | RCC_APB2ENR_SYSCFGEN);
        (void)Io::read(stm32f072::Rcc::apb2enr);
        const auto dma_mapping = Io::read(stm32f072::Syscfg::cfgr1);
        Io::write(stm32f072::Syscfg::cfgr1, (dma_mapping & ~Uart::dma_clear) | Uart::dma_set);
        Io::write(stm32f072::Rcc::cfgr3, Io::read(stm32f072::Rcc::cfgr3) & ~Uart::clock_mask);
        configure_alternate<Io>(tx, Uart::alternate(tx, true), true);
        configure_alternate<Io>(rx, Uart::alternate(rx, false), true);
        initialized_ = true;
        configure_uart(now);
    }
    [[nodiscard]] constexpr bool set_baud(const std::size_t index, const TimestampUs now) noexcept {
        if (!initialized_ || (index >= crsf_baudrates.size())) {
            return false;
        }
        if (requested_ == index) {
            return true;
        }
        requested_ = index;
        if (!busy_) {
            configure_uart(now);
        }
        return true;
    }
    constexpr void next_baud(const TimestampUs now) noexcept {
        if (!initialized_) {
            return;
        }
        requested_ = (requested_ + 1U) % crsf_baudrates.size();
        if (!busy_) {
            configure_uart(now);
        }
    }
    constexpr CrsfError service(const TimestampUs now, const coretx::crsf::Channels& channels,
                                const bool valid, const TimestampUs sampled_at,
                                coretx::multiswitch::Pages* const multiswitch = nullptr,
                                std::optional<bool> arm_switch = std::nullopt) noexcept {
        constexpr auto interval = crsf_uart::receive_error_window;
        if (const auto elapsed = now - error_window_started_; elapsed >= interval) {
            // After a service gap, publish only the latest completed window.
            receive_errors_per_second_ = elapsed < (2U * interval) ? error_window_count_ : 0U;
            error_window_count_ = 0;
            error_window_started_ = now - elapsed % interval;
        }
        link_.service(now);
        channels_valid_ = valid && ((now - sampled_at) < freshness_us);
        if (error_ != CrsfError::none) {
            return error_;
        }
        const auto flags = Io::read(Uart::isr);
        if (const auto dma_flags = Io::read(Rx::isr); (dma_flags & (Rx::error | Tx::error)) != 0) {
            return fail(CrsfError::dma);
        }
        const auto rx_error = acknowledge_receive_errors(flags);
        if (!ready_) {
            constexpr auto acknowledged = USART_ISR_TEACK | USART_ISR_REACK;
            if ((flags & acknowledged) != acknowledged) {
                return (now - started_) >= timeout_us ? fail(CrsfError::ready) : error_;
            }
            ready_ = true;
            if (!powered_) {
                drive<Io>(Assignment::external_module_power,
                          Assignment::external_module_active_high != power_inverted_);
                powered_ = true;
            }
        }
        if ((transmit(now, channels, sampled_at, multiswitch, arm_switch) != CrsfError::none) || !ready_) {
            return error_;
        }
        return receive(now, rx_error);
    }

    [[nodiscard]] constexpr CrsfError error() const noexcept { return error_; }
    [[nodiscard]] constexpr bool busy() const noexcept { return busy_; }
    [[nodiscard]] constexpr bool powered() const noexcept { return powered_; }
    [[nodiscard]] constexpr std::uint32_t frames() const noexcept { return frames_; }
    [[nodiscard]] constexpr std::uint32_t receive_errors() const noexcept {
        return receive_errors_;
    }
    [[nodiscard]] constexpr std::uint32_t receive_errors_per_second() const noexcept {
        return receive_errors_per_second_;
    }
    [[nodiscard]] constexpr const coretx::crsf::Telemetry& telemetry() const noexcept {
        return link_.telemetry;
    }
    [[nodiscard]] constexpr coretx::crsf::Telemetry& telemetry() noexcept { return link_.telemetry; }
    [[nodiscard]] constexpr Client& config() noexcept { return link_.config; }
    [[nodiscard]] constexpr std::uint32_t receive_overruns() const noexcept {
        return receive_overruns_;
    }
    [[nodiscard]] constexpr std::uint32_t baudrate() const noexcept {
        return crsf_baudrates[requested_].rate;
    }
    [[nodiscard]] constexpr std::uint32_t actual_baudrate() const noexcept {
        return stm32f072::cpu_hz / divider(crsf_baudrates[active_].rate);
    }

  private:
    constexpr bool acknowledge_receive_errors(const std::uint32_t flags) noexcept {
        const auto errors =
            flags & std::uint32_t{USART_ISR_PE | USART_ISR_FE | USART_ISR_NE | USART_ISR_ORE};
        if (errors == 0) {
            return false;
        }
        ++receive_errors_;
        ++error_window_count_;
        Io::write(Registers::icr, errors);
        return true;
    }
    constexpr CrsfError transmit(const TimestampUs now, const coretx::crsf::Channels& channels,
                                 const TimestampUs sampled_at,
                                 coretx::multiswitch::Pages* const multiswitch,
                                 std::optional<bool> arm_switch) noexcept {
        if (busy_) {
            const auto remaining = Io::read(Tx::cndtr);
            if (remaining > transmit_size_) {
                return fail(CrsfError::sequence);
            }
            // DMA completion alone does not mean the last stop bit has left the UART.
            if ((remaining != 0) || ((Io::read(Rx::isr) & Tx::complete) == 0) ||
                ((Io::read(Uart::isr) & USART_ISR_TC) == 0)) {
                return (now - started_) >= timeout_us ? fail(CrsfError::timeout) : error_;
            }
            Io::write(Tx::ccr, 0);
            Io::write(Rx::ifcr, Tx::clear);
            Io::write(Uart::icr, USART_ICR_TCCF);
            busy_ = false;
            if (!configuration_frame_) {
                ++frames_;
            }
        }
        if (requested_ != active_) {
            configure_uart(now);
            return error_;
        }
        if (!channels_valid_) {
            return error_;
        }
        const auto period = crsf_baudrates[active_].period_us;
        const auto elapsed = link_.since_channels(now);
        configuration_frame_ = !link_.channels_due(now, period);
        std::optional<std::size_t> multiswitch_slot{};
#if CORETX_ELRS_BIND_MANAGER
        bool bind{};
#endif
        if (!configuration_frame_) {
            if ((now - sampled_at) + CrsfLink<Client>::wire_time(
                    crsf::channels_frame_size(arm_switch), actual_baudrate()) >= freshness_us) {
                return error_;
            }
            prepare_channels(now, channels, arm_switch);
        } else {
            const auto preparation_started = Io::now_us();
            if constexpr (features::multiswitch) {
                multiswitch_slot = multiswitch ? multiswitch->due(now) : std::nullopt;
            }
            const auto config_size = link_.config.next_frame_size();
            if ((config_size != 0) && last_aux_multiswitch_) {
                multiswitch_slot.reset();
            }
            auto size = multiswitch_slot ? coretx::multiswitch::Frame{}.size() : config_size;
            const auto wire_time = [this](std::size_t length) {
                return CrsfLink<Client>::wire_time(length, actual_baudrate()).count();
            };
#if CORETX_ELRS_BIND_MANAGER
            const auto bind_size = link_.bind_frame_size();
            if (bind_size != 0 && elapsed.count() + wire_time(bind_size) + 100U < period.count()) {
                multiswitch_slot.reset();
                size = bind_size;
                bind = true;
            }
#endif
            const auto wire_us = wire_time(size);
            if ((size == 0) || ((elapsed.count() + wire_us + 100U) >= period.count())) {
                return error_;
            }
#if CORETX_ELRS_BIND_MANAGER
            if (bind) {
                transmit_size_ = static_cast<std::uint8_t>(link_.prepare_bind_frame());
            } else
#endif
            if (multiswitch_slot) {
                const auto frame = multiswitch->frame(*multiswitch_slot);
                std::copy(frame.begin(), frame.end(), link_.frame.begin());
                transmit_size_ = static_cast<std::uint8_t>(frame.size());
            } else {
                transmit_size_ = static_cast<std::uint8_t>(link_.config.next_frame(now, link_.frame));
            }
            if (transmit_size_ == 0) {
                return error_;
            }
            const auto preparation = Io::now_us() - preparation_started;
            if (((elapsed.count() + preparation.count() + wire_us + 100U) >= period.count()) ||
                (((now + preparation) - sampled_at) >= freshness_us)) {
                if (!multiswitch_slot
#if CORETX_ELRS_BIND_MANAGER
                    && !bind
#endif
                ) {
                    link_.config.defer_frame();
                }
                multiswitch_slot.reset();
                if (((now + preparation) - sampled_at) >= freshness_us) {
                    return error_;
                }
                if ((elapsed + preparation) < period) {
                    return error_;
                }
                if (((now + preparation) - sampled_at) + CrsfLink<Client>::wire_time(
                        crsf::channels_frame_size(arm_switch), actual_baudrate()) >= freshness_us) {
                    return error_;
                }
                configuration_frame_ = false;
                prepare_channels(now + preparation, channels, arm_switch);
            }
        }
        Io::write(Rx::ifcr, Tx::clear);
        Io::write(Uart::icr, USART_ICR_TCCF);
        Io::write(Tx::cndtr, transmit_size_);
        Io::barrier();
        Io::write(Tx::ccr, DMA_CCR_MINC | DMA_CCR_DIR | DMA_CCR_EN);
        started_ = now;
        busy_ = true;
        if (configuration_frame_) {
#if CORETX_ELRS_BIND_MANAGER
            if (bind) {
                link_.bind_frame_sent(now);
                return error_;
            }
#endif
            last_aux_multiswitch_ = multiswitch_slot.has_value();
            if (multiswitch_slot) {
                multiswitch->sent(*multiswitch_slot, now);
            }
        }
        return error_;
    }
    constexpr void prepare_channels(const TimestampUs now,
                                    const coretx::crsf::Channels& channels,
                                    std::optional<bool> arm_switch) noexcept {
        transmit_size_ = static_cast<std::uint8_t>(link_.prepare_channels(channels, arm_switch));
        link_.channels_sent(now);
    }
    constexpr CrsfError discard_receive() noexcept {
        Io::write(Rx::ifcr, Registers::clear_rx_boundaries);
        const auto remaining = Io::read(Rx::cndtr);
        if (remaining > receive_buffer_.size()) {
            return fail(CrsfError::sequence);
        }
        receive_tail_ = (receive_buffer_.size() - std::size_t{remaining}) % receive_buffer_.size();
        receive_head_ = receive_tail_;
        link_.reset_stream();
        return error_;
    }
    constexpr CrsfError receive(const TimestampUs now, const bool uart_error) noexcept {
        const auto copy_start = Io::now_us();
        const auto flags = Io::read(Rx::isr);
        if ((flags & (Rx::error | Tx::error)) != 0) {
            return fail(CrsfError::dma);
        }
        constexpr std::uint32_t boundaries = Rx::half | Rx::complete;
        Io::write(Rx::ifcr, Registers::clear_rx_boundaries);
        const auto remaining = Io::read(Rx::cndtr);
        if (remaining > receive_buffer_.size()) {
            return fail(CrsfError::sequence);
        }
        const auto head =
            (receive_buffer_.size() - std::size_t{remaining}) % receive_buffer_.size();
        const auto available =
            (head + receive_buffer_.size() - receive_tail_) % receive_buffer_.size();
        const auto queued =
            (receive_head_ + receive_buffer_.size() - receive_tail_) % receive_buffer_.size();
        const auto produced =
            (head + receive_buffer_.size() - receive_head_) % receive_buffer_.size();
        const auto gap = now - receive_serviced_at_;
        receive_serviced_at_ = now;
        if (uart_error) {
            return discard_receive();
        }
        if (((flags & boundaries) == boundaries) ||
            (produced >= (receive_buffer_.size() - queued)) ||
            ((available != 0) && (gap >= coretx::crsf::Telemetry::stale_us))) {
            ++receive_overruns_;
            return discard_receive();
        }
        if (available == 0) {
            receive_head_ = head;
            link_.telemetry.service(now, link_.config);
            return error_;
        }
        const auto count = std::min(available, receive_budget);
        std::array<std::uint8_t, receive_budget> copy{};
        Io::barrier();
        for (std::size_t i{0}; i < count; ++i) {
            copy[i] =
                Io::read8(receive_buffer_.data() + (receive_tail_ + i) % receive_buffer_.size());
        }
        const auto after = Io::read(Rx::cndtr);
        const auto after_flags = Io::read(Rx::isr);
        const auto elapsed = Io::now_us() - copy_start;
        if ((after_flags & (Rx::error | Tx::error)) != 0) {
            return fail(CrsfError::dma);
        }
        if (after > receive_buffer_.size()) {
            return fail(CrsfError::sequence);
        }
        if (acknowledge_receive_errors(Io::read(Uart::isr))) {
            return discard_receive();
        }
        const auto next_head =
            (receive_buffer_.size() - std::size_t{after}) % receive_buffer_.size();
        const auto advanced = (next_head + receive_buffer_.size() - head) % receive_buffer_.size();
        const DurationUs wrap_us{
            static_cast<std::uint32_t>(receive_buffer_.size() * crsf_uart::bits_per_byte *
                                       crsf_uart::microseconds_per_second / actual_baudrate())};
        // Check before parsing: DMA must not have reached any copied, unread data.
        if ((advanced >= (receive_buffer_.size() - available)) ||
            ((after_flags & boundaries) == boundaries) || (elapsed >= wrap_us)) {
            ++receive_overruns_;
            return discard_receive();
        }
        receive_tail_ = (receive_tail_ + count) % receive_buffer_.size();
        receive_head_ = next_head;
        for (std::size_t i{0}; i < count; ++i) {
            link_.receive(copy[i], now);
        }
        return error_;
    }

    [[nodiscard]] static constexpr std::uint32_t divider(const std::uint32_t baud) noexcept {
        return (stm32f072::cpu_hz + baud / 2U) / baud;
    }
    constexpr void stop() noexcept {
        Io::write(Tx::ccr, 0);
        Io::write(Rx::ccr, 0);
        Io::write(Uart::cr1, 0);
        Io::write(Uart::cr3, 0);
        busy_ = false;
        ready_ = false;
        link_.telemetry.invalidate();
        link_.config.transport_lost();
    }
    constexpr void configure_uart(const TimestampUs now) noexcept {
        stop();
        Io::write(Uart::reset_register, Io::read(Uart::reset_register) | Uart::reset_mask);
        Io::write(Uart::reset_register, Io::read(Uart::reset_register) & ~Uart::reset_mask);
        active_ = requested_;
        const auto ticks = divider(crsf_baudrates[active_].rate);
        const bool over8 = ticks < crsf_uart::normal_oversampling;
        constexpr auto fraction = crsf_uart::over8_fraction_mask;
        Io::write(Uart::brr, over8 ? ((ticks & ~fraction) << 1) | (ticks & fraction) : ticks);
        Io::write(Uart::cr2, 0);
        Io::write(Uart::cr3, USART_CR3_DMAR | USART_CR3_DMAT);
        Io::write(Uart::icr, USART_ICR_TCCF | USART_ICR_PECF | USART_ICR_FECF | USART_ICR_NCF |
                                 USART_ICR_ORECF | USART_ICR_IDLECF);
        Io::write(Rx::ifcr, Rx::clear | Tx::clear);
        Io::write(Rx::cpar, Uart::rdr);
        receive_tail_ = 0;
        receive_head_ = 0;
        receive_serviced_at_ = now;
        Io::write_address(Rx::cmar, receive_buffer_.data());
        Io::write(Rx::cndtr, static_cast<std::uint32_t>(receive_buffer_.size()));
        Io::write(Rx::ccr, DMA_CCR_MINC | DMA_CCR_CIRC | DMA_CCR_EN);
        Io::write(Tx::cpar, Uart::tdr);
        Io::write_address(Tx::cmar, link_.frame.data());
        Io::write(Uart::cr1,
                  USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | (over8 ? USART_CR1_OVER8 : 0U));
        started_ = now;
        link_.reset_schedule();
        channels_valid_ = false;
        error_ = CrsfError::none;
    }
    constexpr CrsfError fail(const CrsfError error) noexcept {
#if CORETX_ELRS_BIND_MANAGER
        link_.bind_transport_lost();
#endif
        stop();
        channels_valid_ = false;
        error_ = error;
        return error_;
    }

    CrsfLink<Client> link_{};
    std::array<std::uint8_t, receive_buffer_size> receive_buffer_{};
    std::size_t receive_tail_{};
    std::size_t receive_head_{};
    std::size_t active_{crsf_default_baudrate_index};
    std::size_t requested_{crsf_default_baudrate_index};
    TimestampUs started_{};
    std::uint32_t frames_{};
    std::uint32_t receive_errors_{};
    TimestampUs error_window_started_{};
    std::uint32_t error_window_count_{};
    std::uint32_t receive_errors_per_second_{};
    TimestampUs receive_serviced_at_{};
    std::uint32_t receive_overruns_{};
    CrsfError error_{CrsfError::not_initialized};
    bool initialized_{};
    bool powered_{};
    bool power_inverted_{};
    bool ready_{};
    bool busy_{};
    bool channels_valid_{};
    bool configuration_frame_{};
    bool last_aux_multiswitch_{};
    std::uint8_t transmit_size_{};
};

} // namespace detail

template <typename Io, typename Assignment, typename Client> class Crsf {
  public:
    Crsf() = delete;

    static void set_power_inverted(const bool inverted) noexcept {
        state().set_power_inverted(inverted);
    }
    static void power_off() noexcept { state().power_off(); }
    static void initialize(const TimestampUs now) noexcept { state().initialize(now); }
    static void next_baud(const TimestampUs now) noexcept { state().next_baud(now); }
    [[nodiscard]] static bool set_baud(const std::size_t index, const TimestampUs now) noexcept {
        return state().set_baud(index, now);
    }
    [[nodiscard]] static CrsfError
    service(const TimestampUs now, const coretx::crsf::Channels& channels, const bool valid,
            const TimestampUs sampled_at,
            coretx::multiswitch::Pages* const multiswitch = nullptr,
            std::optional<bool> arm_switch = std::nullopt) noexcept {
        return state().service(now, channels, valid, sampled_at, multiswitch, arm_switch);
    }
    [[nodiscard]] static CrsfError error() noexcept { return state().error(); }
    [[nodiscard]] static bool busy() noexcept { return state().busy(); }
    [[nodiscard]] static bool powered() noexcept { return state().powered(); }
    [[nodiscard]] static std::uint32_t frames() noexcept { return state().frames(); }
    [[nodiscard]] static std::uint32_t receive_errors() noexcept {
        return state().receive_errors();
    }
    [[nodiscard]] static std::uint32_t receive_errors_per_second() noexcept {
        return state().receive_errors_per_second();
    }
    [[nodiscard]] static coretx::crsf::Telemetry& telemetry() noexcept {
        return state().telemetry();
    }
    [[nodiscard]] static Client& config() noexcept { return state().config(); }
    [[nodiscard]] static std::uint32_t receive_overruns() noexcept {
        return state().receive_overruns();
    }
    [[nodiscard]] static std::uint32_t baudrate() noexcept { return state().baudrate(); }
    [[nodiscard]] static std::uint32_t actual_baudrate() noexcept {
        return state().actual_baudrate();
    }

  private:
    static detail::CrsfState<Io, Assignment, Client>& state() noexcept {
        if (!state_storage_) {
            state_storage_.emplace();
        }
        return *state_storage_;
    }
    // Construct in place so the zero-filled transport/configuration buffers stay in BSS.
    inline static constinit std::optional<detail::CrsfState<Io, Assignment, Client>>
        state_storage_{};
};

} // namespace coretx::firmware
