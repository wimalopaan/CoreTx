// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/radio/afhds2a_link.hpp"
#include "platform/stm32f072/clock.hpp"

namespace coretx::firmware {

class InterruptGuard {
  public:
    InterruptGuard() noexcept : previous_(__get_PRIMASK()) { __disable_irq(); }
    ~InterruptGuard() {
        __DMB();
        __set_PRIMASK(previous_);
    }
    InterruptGuard(const InterruptGuard&) = delete;
    InterruptGuard& operator=(const InterruptGuard&) = delete;

  private:
    std::uint32_t previous_;
};

template <typename Io, typename Guard, typename Assignment> class RadioTimer {
    using Timer = stm32f072::TimerTraits<Assignment::clock_timer>;
    using Edge = stm32f072::ExtiTraits<Assignment::radio.status>;
    static_assert(Assignment::clock_timer == 2, "Radio compare shares the system TIM2 clock");
    inline static constexpr auto irq_mask =
        (std::uint32_t{1} << Timer::irq) | (std::uint32_t{1} << Edge::irq);
    inline static constexpr auto gio2_line = Edge::line;
    using Handler = DurationUs (*)(void*, bool) noexcept;

  public:
    RadioTimer() = delete;
    inline static constexpr auto interval = detail::afhds2a_config::poll_interval;

    [[nodiscard]] static TimestampUs now() noexcept {
        return Clock<Io, Assignment::clock_timer>::sample();
    }

    static void start(const Handler handler, void* const object) noexcept {
        const Guard guard{};
        stop();
        handler_ = handler;
        object_ = object;
        for (const auto irq : {Timer::irq, Edge::irq}) {
            Io::write(stm32f072::Nvic::ip(static_cast<unsigned>(irq) / 4U),
                      Io::read(stm32f072::Nvic::ip(static_cast<unsigned>(irq) / 4U)) &
                          ~(std::uint32_t{0xFF} << ((irq % 4) * 8)));
        }
        Io::write(stm32f072::Rcc::apb2enr,
                  Io::read(stm32f072::Rcc::apb2enr) | RCC_APB2ENR_SYSCFGCOMPEN);
        (void)Io::read(stm32f072::Rcc::apb2enr);
        Io::write(Edge::route_register,
                  (Io::read(Edge::route_register) & ~Edge::route_mask) | Edge::route);
        Io::write(stm32f072::Exti::ftsr, Io::read(stm32f072::Exti::ftsr) | gio2_line);
        Io::write(stm32f072::Exti::rtsr, Io::read(stm32f072::Exti::rtsr) & ~gio2_line);
        Io::write(stm32f072::Exti::pr, gio2_line);
        Io::write(stm32f072::Exti::imr, Io::read(stm32f072::Exti::imr) | gio2_line);
        Io::write(Timer::ccr1, (now() + interval).count());
        Io::write(Timer::dier, Io::read(Timer::dier) | TIM_DIER_CC1IE);
        Io::write(stm32f072::Nvic::iser, irq_mask);
    }

    static void stop() noexcept {
        const Guard guard{};
        Io::write(stm32f072::Nvic::icer, irq_mask);
        Io::write(stm32f072::Exti::imr, Io::read(stm32f072::Exti::imr) & ~gio2_line);
        Io::write(stm32f072::Exti::pr, gio2_line);
        Io::write(Timer::dier, Io::read(Timer::dier) & ~std::uint32_t{TIM_DIER_CC1IE});
        Io::write(Timer::sr, ~std::uint32_t{TIM_SR_CC1IF});
        Io::write(stm32f072::Nvic::icpr, irq_mask);
        handler_ = nullptr;
        object_ = nullptr;
    }

    static void interrupt() noexcept {
        if ((Io::read(Timer::sr) & TIM_SR_CC1IF) == 0) {
            return;
        }
        Io::write(Timer::sr, ~std::uint32_t{TIM_SR_CC1IF});
        if (!handler_) {
            return;
        }
        dispatch(false);
    }

    static void gio2_interrupt() noexcept {
        if ((Io::read(stm32f072::Exti::pr) & gio2_line) == 0) {
            return;
        }
        Io::write(stm32f072::Exti::pr, gio2_line);
        if (handler_) {
            dispatch(true);
        }
    }

  private:
    static void dispatch(const bool gio2) noexcept {
        const auto delay = handler_(object_, gio2);
        // Rearm from the live counter: a delayed interrupt must not miss a compare until wrap.
        Io::write(Timer::ccr1, (now() + delay).count());
    }
    inline static Handler handler_{};
    inline static void* object_{};
};

template <typename Bus, typename Timer, typename Guard = InterruptGuard> class TimedAfhds2a {
  public:
    TimedAfhds2a() noexcept = default;
    TimedAfhds2a(const TimedAfhds2a&) = delete;
    TimedAfhds2a& operator=(const TimedAfhds2a&) = delete;

    struct Radio : Bus {
        [[nodiscard]] static A7105Info info() noexcept {
            const Guard guard{};
            return Bus::info();
        }
    };

    void initialize(const afhds2a::TxId tx, const afhds2a::RxId rx,
                    const TimestampUs now,
                    const afhds2a::ChannelMode mode = afhds2a::ChannelMode::standard14,
                    const afhds2a::ReceiverOutput output = afhds2a::ReceiverOutput::ibus) noexcept {
        const Guard guard{};
        Timer::stop();
        valid_ = false;
        sampled_at_ = now;
        core_.initialize(tx, rx, now, mode, output);
        Timer::start(interrupt, this);
    }
    void activate() noexcept {
        const Guard guard{};
        core_.activate();
    }
    void deactivate() noexcept {
        const Guard guard{};
        core_.deactivate();
    }
    void set_channel_mode(const afhds2a::ChannelMode mode) noexcept {
        const Guard guard{};
        core_.set_channel_mode(mode);
    }
    void set_receiver_output(const afhds2a::ReceiverOutput output) noexcept {
        const Guard guard{};
        core_.set_receiver_output(output);
    }
    [[nodiscard]] bool bind(const TimestampUs now) noexcept {
        const Guard guard{};
        return core_.bind(now);
    }
    void service(const TimestampUs, const afhds2a::Channels& channels, const bool valid,
                 const TimestampUs sampled_at) noexcept {
        const Guard guard{};
        channels_ = channels;
        valid_ = valid;
        sampled_at_ = sampled_at;
    }
    [[nodiscard]] bool ready() const noexcept {
        const Guard guard{};
        return core_.ready();
    }
    [[nodiscard]] Afhds2aError error() const noexcept {
        const Guard guard{};
        return core_.error();
    }
    [[nodiscard]] afhds2a::Session session() const noexcept {
        const Guard guard{};
        return core_.session();
    }
    [[nodiscard]] afhds2a::ReceiverTelemetry telemetry() const noexcept {
        const Guard guard{};
        return core_.telemetry();
    }
    [[nodiscard]] bool take_receiver_changed() noexcept {
        const Guard guard{};
        return core_.take_receiver_changed();
    }

  private:
    static DurationUs interrupt(void* const object, const bool gio2) noexcept {
        auto& self = *static_cast<TimedAfhds2a*>(object);
        if (gio2) {
            self.core_.gio2_event();
        }
        self.core_.service(Timer::now(), self.channels_, self.valid_, self.sampled_at_);
        return self.core_.service_interval();
    }
    Afhds2a<Bus> core_{};
    afhds2a::Channels channels_{};
    TimestampUs sampled_at_{};
    bool valid_{};
};

} // namespace coretx::firmware
