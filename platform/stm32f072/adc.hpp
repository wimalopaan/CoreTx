// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/features.hpp"
#include "coretx/ui/translation.hpp"

#include "platform/stm32f072/gpio.hpp"
#include "platform/stm32f072/peripherals.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <string_view>

namespace coretx::firmware {

[[nodiscard]] constexpr std::int32_t battery_millivolts(const std::uint16_t raw) noexcept {
    // OpenI6X nominal stock scaling, translated from half-resolution ADC to mV.
    return static_cast<std::int32_t>((std::uint32_t{raw} * 1000U + 210U) / 421U + 200U);
}

enum class AdcError : std::uint8_t {
    none,
    not_initialized,
    calibration,
    ready,
    overrun,
    timeout,
    sequence,
    dma
};
enum class ScanEvent : std::uint8_t { pending, complete, failed };

inline constexpr std::uint32_t adc_dma_configuration =
    DMA_CCR_MINC | DMA_CCR_PSIZE_0 | DMA_CCR_MSIZE_0 | DMA_CCR_PL_1 | DMA_CCR_CIRC;

inline constexpr bool coherent_adc_snapshots = features::coherent_adc_snapshots;

namespace detail {

template <typename Io, typename Assignment, const auto &Inputs = Assignment::gimbal_inputs,
          bool Coherent = coherent_adc_snapshots>
class AdcState {
    using Registers = stm32f072::AdcTraits<Assignment::adc>;
    using Dma = stm32f072::DmaTraits<Assignment::adc_dma>;
    static_assert(Assignment::adc_dma == Registers::dma, "Invalid ADC DMA channel");
    static constexpr auto configuration = adc_dma_configuration;

  public:
    using Samples = std::array<std::uint16_t, Inputs.size()>;
    static constexpr DurationUs scan_period_us{5'000};
    static constexpr DurationUs scan_timeout_us{10'000};
    // (239.5 sampling + 12.5 conversion) cycles at 12 MHz per channel.
    static constexpr DurationUs half_period_us{Inputs.size() * 21U};
    [[nodiscard]] constexpr AdcError
    initialize(const std::uint32_t attempts = stm32f072::ready_timeout) noexcept {
        Io::write(stm32f072::Rcc::ahbenr, Io::read(stm32f072::Rcc::ahbenr) | RCC_AHBENR_DMA1EN);
        (void)Io::read(stm32f072::Rcc::ahbenr);
        // Stop DMA before clearing or reusing its destination buffer.
        Io::write(Dma::ccr, 0);
        const bool extended = extended_;
        *this = {};
        extended_ = extended;
        scan_count_ = extended_ ? Inputs.size() : std::min<std::size_t>(Inputs.size(), 11);
        Io::write(Dma::ifcr, Dma::clear);
        Io::write(Dma::cpar, Registers::dr);
        Io::write_address(Dma::cmar, pending_.data());
        Io::write(Dma::ccr, configuration);
        error_ = AdcError::none;
        // The reset guarantees ADEN=0, required before ADC calibration.
        Io::write(stm32f072::Rcc::ahbenr, Io::read(stm32f072::Rcc::ahbenr) | gpio_clocks());
        (void)Io::read(stm32f072::Rcc::ahbenr);
        Io::write(Registers::enable_register,
                  Io::read(Registers::enable_register) | Registers::enable_mask);
        (void)Io::read(Registers::enable_register);
        Io::write(Registers::reset_register,
                  Io::read(Registers::reset_register) | Registers::reset_mask);
        Io::write(Registers::reset_register,
                  Io::read(Registers::reset_register) & ~Registers::reset_mask);
        for (std::size_t i{0}; i < scan_count_; ++i) {
            configure<Io>(Inputs[i].pin, true);
        }
        Io::write(Registers::cfgr2, ADC_CFGR2_CKMODE_1); // 48 MHz PCLK / 4 = 12 MHz ADC clock.
        Io::write(Registers::cr, ADC_CR_ADCAL);
        if (!stm32f072::wait_for<Io>(Registers::cr, ADC_CR_ADCAL, 0, attempts)) {
            return fail(AdcError::calibration);
        }
        Io::write(Registers::chselr, channel_mask(scan_count_));
        Io::write(Registers::smpr, ADC_SMPR_SMP); // 239.5-cycle sampling, suitable for pots.
        Io::write(Registers::cfgr1, ADC_CFGR1_DMAEN | ADC_CFGR1_DMACFG | ADC_CFGR1_CONT);
        Io::write(Registers::isr, ADC_ISR_ADRDY | ADC_ISR_EOSEQ | ADC_ISR_OVR);
        // Four ADC clocks after calibration; defer enabling instead of busy-waiting.
        started_ = Io::now_us();
        enabling_ = true;
        initialized_ = true;
        return error_;
    }
    [[nodiscard]] constexpr ScanEvent service(const TimestampUs now) noexcept {
        if (!initialized_ || (error_ != AdcError::none)) {
            return ScanEvent::failed;
        }
        if (enabling_) {
            if ((now - started_) >= scan_timeout_us) {
                (void)fail(AdcError::ready);
                return ScanEvent::failed;
            }
            if (!enabled_ && ((now - started_) >= 2_us)) {
                Io::write(Registers::cr, ADC_CR_ADEN);
                enabled_ = true;
            }
            if (enabled_ && ((Io::read(Registers::isr) & ADC_ISR_ADRDY) != 0)) {
                enabling_ = false;
            }
            return ScanEvent::pending;
        }
        if (!busy_) {
            Io::write(Registers::isr, ADC_ISR_EOSEQ | ADC_ISR_OVR);
            Io::write(Dma::ifcr, Dma::clear);
            Io::write(Dma::cndtr, static_cast<std::uint32_t>(scan_count_ * (Coherent ? 2 : 1)));
            Io::write(Dma::ccr, configuration | DMA_CCR_EN);
            Io::write(Registers::cr, Io::read(Registers::cr) | ADC_CR_ADSTART);
            started_ = now;
            busy_ = true;
            return ScanEvent::pending;
        }
        const auto flags = Io::read(Registers::isr);
        const auto dma_flags = Io::read(Dma::isr);
        if ((dma_flags & Dma::error) != 0) {
            (void)fail(AdcError::dma);
            return ScanEvent::failed;
        }
        if ((flags & ADC_ISR_OVR) != 0) {
            (void)fail(AdcError::overrun);
            return ScanEvent::failed;
        }
        if (valid_ && ((now - started_) < scan_period_us)) {
            return ScanEvent::pending;
        }
        TimestampUs copy_start{};
        if constexpr (Coherent) {
            copy_start = Io::now_us();
        }
        const auto remaining = Io::read(Dma::cndtr);
        if ((remaining > (scan_count_ * (Coherent ? 2 : 1))) ||
            ((Io::read(Registers::cr) & ADC_CR_ADSTART) == 0)) {
            (void)fail(AdcError::sequence);
            return ScanEvent::failed;
        }
        const bool second_half = Coherent && (remaining > scan_count_);
        // In circular mode, a zero count is the reload boundary, not a stable half.
        const auto ready_flag = !Coherent        ? Dma::complete
                                : remaining == 0 ? 0U
                                : second_half    ? Dma::complete
                                                 : Dma::half;
        if ((dma_flags & ready_flag) == 0) {
            // A late service call is not a stalled ADC if DMA has completed a scan.
            if ((now - started_) >= scan_timeout_us) {
                (void)fail(AdcError::timeout);
                return ScanEvent::failed;
            }
            return ScanEvent::pending;
        }
        Io::write(Dma::ifcr, Dma::half | Dma::complete);
        Samples candidate{};
        const auto offset = second_half ? scan_count_ : 0U;
        for (std::size_t i{0}; i < scan_count_; ++i) {
            candidate[i] = Io::read16(pending_.data() + offset + i);
        }
        bool raced{};
        if constexpr (Coherent) {
            const auto after = Io::read(Dma::cndtr);
            const auto elapsed = Io::now_us() - copy_start;
            // The time bound rules out a full ring wrap (same half before and after).
            raced = (after == 0) || (after > (scan_count_ * 2)) ||
                    ((after > scan_count_) != second_half) ||
                    (elapsed >= DurationUs{static_cast<std::uint32_t>(scan_count_ * 21U)});
        }
        if ((Io::read(Dma::isr) & Dma::error) != 0) {
            (void)fail(AdcError::dma);
            return ScanEvent::failed;
        }
        if ((Io::read(Registers::isr) & ADC_ISR_OVR) != 0) {
            (void)fail(AdcError::overrun);
            return ScanEvent::failed;
        }
        if (raced) {
            ++discarded_;
            if ((now - started_) >= scan_timeout_us) {
                (void)fail(AdcError::timeout);
                return ScanEvent::failed;
            }
            return ScanEvent::pending;
        }
        samples_ = candidate;
        valid_ = true;
        started_ = now;
        return ScanEvent::complete;
    }

    [[nodiscard]] constexpr const Samples &samples() const noexcept { return samples_; }
    [[nodiscard]] constexpr bool valid() const noexcept { return valid_; }
    [[nodiscard]] constexpr AdcError error() const noexcept { return error_; }
    [[nodiscard]] constexpr bool initializing() const noexcept { return enabling_; }
    [[nodiscard]] constexpr std::uint32_t discarded() const noexcept { return discarded_; }
    [[nodiscard]] constexpr AdcError set_extended(const bool enabled) noexcept {
        extended_ = enabled && (Inputs.size() > 11);
        return initialize(stm32f072::ready_timeout);
    }

  private:
    static constexpr std::uint32_t channel_mask(const std::size_t count) noexcept {
        std::uint32_t mask{};
        for (std::size_t i{0}; i < count; ++i) {
            mask |= Inputs[i].channel;
        }
        return mask;
    }

    static constexpr std::size_t first_invalid_input() noexcept {
        std::uint32_t previous{};
        for (std::size_t i{0}; i < Inputs.size(); ++i) {
            const auto &input = Inputs[i];
            const auto expected = Registers::channel(input.pin);
            if ((input.channel != expected) || (input.channel <= previous)) {
                return i;
            }
            previous = input.channel;
        }
        return Inputs.size();
    }

    static constexpr auto invalid_input = first_invalid_input();
    static_assert(!Inputs.empty(), "ADC input table must not be empty");
    static_assert(invalid_input == Inputs.size(), [] {
        constexpr std::string_view prefix = "Invalid ADC pin, channel or scan order at input index ";
        constexpr auto width = [] {
            std::size_t digits{1};
            for (auto rest{invalid_input}; rest >= 10; rest /= 10) {
                ++digits;
            }
            return digits;
        }();
        std::array<char, prefix.size() + width> message{};
        std::copy(prefix.begin(), prefix.end(), message.begin());
        auto index = invalid_input;
        for (auto i{message.size()}; i > prefix.size(); --i) {
            message[i - 1] = static_cast<char>('0' + index % 10);
            index /= 10;
        }
        return message;
    }());
    static_assert(invalid_input != Inputs.size() ||
                      (static_cast<std::size_t>(std::popcount(channel_mask(Inputs.size()))) ==
                       Inputs.size()),
                  "ADC inputs must have distinct one-bit channel masks");

    static constexpr std::uint32_t gpio_clocks() noexcept {
        std::uint32_t clocks{};
        for (const auto &input : Inputs) {
            clocks |= gpio_clock(input.pin);
        }
        return clocks;
    }
    constexpr AdcError fail(const AdcError error) noexcept {
        Io::write(Dma::ccr, configuration);
        if ((Io::read(Registers::cr) & ADC_CR_ADSTART) != 0) {
            Io::write(Registers::cr, Io::read(Registers::cr) | ADC_CR_ADSTP);
        }
        error_ = error;
        valid_ = false;
        busy_ = false;
        enabling_ = false;
        return error_;
    }

    std::array<std::uint16_t, Inputs.size() * (Coherent ? 2 : 1)> pending_{};
    Samples samples_{};
    TimestampUs started_{};
    std::uint32_t discarded_{};
    AdcError error_{AdcError::not_initialized};
    bool initialized_{};
    bool enabling_{};
    bool enabled_{};
    bool busy_{};
    bool valid_{};
    bool extended_{};
    std::size_t scan_count_{std::min<std::size_t>(Inputs.size(), 11)};
};

} // namespace detail

template <typename Io, typename Assignment, const auto &Inputs = Assignment::gimbal_inputs,
          bool Coherent = coherent_adc_snapshots>
class Adc {
    using State = detail::AdcState<Io, Assignment, Inputs, Coherent>;

  public:
    Adc() = delete;
    using Samples = typename State::Samples;
    inline static constexpr auto scan_period_us = State::scan_period_us;
    inline static constexpr auto scan_timeout_us = State::scan_timeout_us;
    inline static constexpr auto half_period_us = State::half_period_us;

    [[nodiscard]] static AdcError
    initialize(const std::uint32_t attempts = stm32f072::ready_timeout) noexcept {
        return state_.initialize(attempts);
    }
    [[nodiscard]] static ScanEvent service(const TimestampUs now) noexcept {
        return state_.service(now);
    }
    [[nodiscard]] static const Samples &samples() noexcept { return state_.samples(); }
    [[nodiscard]] static bool valid() noexcept { return state_.valid(); }
    [[nodiscard]] static AdcError error() noexcept { return state_.error(); }
    [[nodiscard]] static bool initializing() noexcept { return state_.initializing(); }
    [[nodiscard]] static std::uint32_t discarded() noexcept { return state_.discarded(); }
    [[nodiscard]] static AdcError set_extended(const bool enabled) noexcept {
        return state_.set_extended(enabled);
    }

  private:
    inline static constinit State state_{};
};

[[nodiscard]] constexpr const char *error_message(const AdcError error) noexcept {
    switch (error) {
    case AdcError::none:
        return nullptr;
    case AdcError::not_initialized:
        return coretx::ui::tr::not_initialized;
    case AdcError::calibration:
        return coretx::ui::tr::cal_timeout;
    case AdcError::ready:
        return coretx::ui::tr::ready_timeout;
    case AdcError::overrun:
        return coretx::ui::tr::overrun;
    case AdcError::timeout:
        return coretx::ui::tr::scan_timeout;
    case AdcError::sequence:
        return coretx::ui::tr::scan_length;
    case AdcError::dma:
        return coretx::ui::tr::dma_transfer;
    }
    return coretx::ui::tr::unknown_adc_error;
}

} // namespace coretx::firmware
