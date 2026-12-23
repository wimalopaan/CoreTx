// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/application.hpp"
#include "boards/common/button_navigation.hpp"
#include "boards/common/power_button.hpp"
#include "platform/stm32f4/adc.hpp"
#include "platform/stm32f4/adc_dma.hpp"
#include "platform/stm32f4/gpio.hpp"
#include "platform/stm32/lcd.hpp"
#include "platform/stm32f4/watchdog.hpp"

extern "C" std::uint32_t __stack_limit;

namespace coretx::stm32f4 {

using firmware::AdcError;
using firmware::BasicButtonNavigation;
using firmware::ButtonOrder;
using firmware::I2cError;
using firmware::Key;
using firmware::PowerButton;
using firmware::ScanEvent;
using firmware::StorageProbeResult;
using firmware::StorageProbeState;
using literals::operator""_us;

struct Switch {
    stm32f4::Pin high;
    stm32f4::Pin low{};
    bool three_position{};
};
struct AnalogSlot {
    stm32f4::Analog input;
    std::size_t slot;
};

// In-memory settings for boards without a selected persistent backend.
struct VolatileMemory {
    inline static constexpr std::size_t page_size = 64;
    static void initialize() noexcept {
        bytes_.fill(0xFF);
        error_ = I2cError::none;
    }
    static constexpr void select(std::uint8_t) noexcept {}
    static constexpr void service(TimestampUs) noexcept {}
    static constexpr bool busy() noexcept { return false; }
    static constexpr std::uint8_t acknowledged() noexcept { return 1; }
    static constexpr StorageProbeState state() noexcept { return StorageProbeState::found; }
    static StorageProbeResult result() noexcept { return {state(), error_, acknowledged()}; }
    static I2cError error() noexcept { return error_; }
    static bool read(const std::uint16_t address, const std::span<std::uint8_t> bytes) noexcept {
        if (!valid(address, bytes.size())) {
            return false;
        }
        std::copy_n(bytes_.begin() + address, bytes.size(), bytes.begin());
        return true;
    }
    static bool write(const std::uint16_t address,
                      const std::span<const std::uint8_t> bytes) noexcept {
        if (!valid(address, bytes.size())) {
            return false;
        }
        std::copy(bytes.begin(), bytes.end(), bytes_.begin() + address);
        return true;
    }

  private:
    static bool valid(const std::uint16_t address, const std::size_t size) noexcept {
        const bool ok = address < bytes_.size() && size != 0 && size <= bytes_.size() - address &&
                        size <= page_size - address % page_size;
        error_ = ok ? I2cError::none : I2cError::invalid_request;
        return ok;
    }
    inline static std::array<std::uint8_t, firmware::models::memory_size> bytes_{};
    inline static I2cError error_{};
};

template <typename Io, typename Pins> struct Board {
    using Hardware = Pins;
    using Memory = VolatileMemory;
    using Probe = VolatileMemory;
    using Display = stm32::SpiLcd<Io, Pins>;
    using Power = PowerButton;
    using Radio = void;
    using InternalRFModule = void;
    using ExternalRFModule = void;
    inline static constexpr auto name = Pins::name;
    inline static constexpr bool sb_three_position = true;
    inline static constexpr std::uint32_t stack_marker = 0xC012A5F4;

    [[nodiscard]] static constexpr InputSetup input_defaults() noexcept {
        InputSetup setup{true};
        for (std::size_t i = 0; i < Pins::switches.size(); ++i) {
            setup.modes[i] = Pins::switches[i].three_position ? InputMode::three_position
                                                              : InputMode::two_position;
        }
        setup.modes[5] = Pins::second_pot ? InputMode::pot : InputMode::off;
        if constexpr (firmware::input_profile.fixed_analogs != 0) {
            std::fill_n(setup.modes.begin() + 6, firmware::input_profile.fixed_analogs,
                        InputMode::pot);
        }
        if constexpr (requires { Pins::extra_switch; }) {
            setup.set_digital_mode(0, DigitalInputMode::two_position);
        }
        setup.external_module = false;
        return setup;
    }

    struct Adc {
        using Driver = stm32f4::Adc<Io>;
        using Dma = stm32f4::AdcDma<Io, Pins::analogs>;
        static constexpr bool use_dma = requires { Pins::adc_dma; };

        static AdcError initialize() noexcept {
            constexpr auto analogs = [] {
                std::array<stm32f4::Analog, Pins::analogs.size()> inputs{};
                std::ranges::transform(Pins::analogs, inputs.begin(), &AnalogSlot::input);
                return inputs;
            }();
            static_assert(std::ranges::all_of(Pins::analogs, [](const auto& analog) {
                return analog.slot < firmware::adc_input_count;
            }));
            if constexpr (use_dma) {
                if (const auto error = Dma::initialize(); error != AdcError::none) {
                    return error_ = error;
                }
            } else {
                Driver::initialize(analogs);
            }
            for (const auto& sw : Pins::switches) {
                stm32f4::configure<Io>(sw.high, 0, 1);
                if (sw.three_position) {
                    stm32f4::configure<Io>(sw.low, 0, 1);
                }
            }
            return AdcError::none;
        }
        static AdcError set_extended(const bool enabled) noexcept {
            return enabled ? AdcError::sequence : AdcError::none;
        }
        static ScanEvent service(const TimestampUs now) noexcept {
            if constexpr (use_dma) {
                if (const auto event = Dma::service(now, samples_); event != ScanEvent::complete) {
                    if (event == ScanEvent::failed) {
                        error_ = Dma::error();
                    }
                    return event;
                }
            } else {
                if (sampled_ && (now - last_) < 5'000_us) {
                    return ScanEvent::pending;
                }
                sampled_ = true;
                last_ = now;
                for (const auto& analog : Pins::analogs) {
                    if (!Driver::sample(analog.input, samples_[analog.slot])) {
                        error_ = AdcError::timeout;
                        return ScanEvent::failed;
                    }
                }
            }
            for (std::size_t i = 0; i < Pins::switches.size(); ++i) {
                const auto& sw = Pins::switches[i];
                const bool high = pressed(sw.high), low = sw.three_position && pressed(sw.low);
                if (high && low) {
                    error_ = AdcError::sequence;
                    return ScanEvent::failed;
                }
                samples_[switch_slots[i]] = high ? 4095 : low || !sw.three_position ? 0 : 2048;
            }
            error_ = AdcError::none;
            return ScanEvent::complete;
        }
        static AdcError error() noexcept { return error_; }
        static TimestampUs sampled_at() noexcept requires(use_dma) { return Dma::sampled_at(); }
        static const auto& samples() noexcept { return samples_; }

      private:
        inline static constexpr std::array<std::size_t, 4> switch_slots{4, 5, 8, 9};
        inline static std::array<std::uint16_t, firmware::adc_input_count> samples_{};
        inline static TimestampUs last_{};
        inline static AdcError error_{};
        inline static bool sampled_{};
    };

    struct Keys {
        static void initialize() noexcept {
            for (const auto pin : Pins::keys) {
                stm32f4::configure<Io>(pin, 0, 1);
            }
            if constexpr (requires { Pins::shortcut_keys; }) {
                for (const auto pin : Pins::shortcut_keys) {
                    stm32f4::configure<Io>(pin, 0, 1);
                }
            }
            if constexpr (requires { Pins::page_key; }) {
                stm32f4::configure<Io>(Pins::page_key, 0, 1);
            }
            if constexpr (requires { Pins::menu_key; }) {
                stm32f4::configure<Io>(Pins::menu_key, 0, 1);
            }
            for (const auto pin : Pins::trims) {
                stm32f4::configure<Io>(pin, 0, 1);
            }
            for (const auto pin : Pins::encoder) {
                stm32f4::configure<Io>(pin, 0, 1);
            }
            previous_ = encoder_state();
        }
        static Key service(const TimestampUs now) noexcept {
            const auto key = navigation_.service(now, button_mask(), mask(Pins::trims));
            const auto current = encoder_state();
            if ((current ^ previous_) == 3U) {
                steps_ = 0;
            } else {
                constexpr std::array<int, 16> delta{0, 1, -1, 0, -1, 0, 0, 1,
                                                     1, 0, 0, -1, 0, -1, 1, 0};
                steps_ += delta[previous_ * 4U + current];
            }
            previous_ = current;
            if (steps_ == Pins::encoder_steps_per_detent ||
                steps_ == -Pins::encoder_steps_per_detent) {
                const bool up = (steps_ > 0) != Pins::encoder_inverted;
                steps_ = 0;
                if (key == Key::none) {
                    return up ? Key::up : Key::down;
                }
            }
            return key;
        }
        static bool ok_held() noexcept { return navigation_.ok_held(); }
        static std::uint8_t trim_buttons() noexcept { return navigation_.trims(); }
        static bool active() noexcept { return button_mask() != 0 || trim_buttons() != 0; }

      private:
        static std::uint8_t button_mask() noexcept {
            auto buttons = mask(Pins::keys);
            if constexpr (requires { Pins::shortcut_keys; }) {
                buttons |= static_cast<std::uint8_t>(
                    mask(Pins::shortcut_keys) << firmware::button_detail::pocket_shortcut_shift);
            }
            if constexpr (requires { Pins::page_key; }) {
                if (pressed(Pins::page_key)) {
                    buttons |= 8U;
                }
            }
            if constexpr (requires { Pins::menu_key; }) {
                if (pressed(Pins::menu_key)) {
                    buttons |= firmware::button_detail::menu_mask;
                }
            }
            return buttons;
        }
        inline static BasicButtonNavigation<
            requires { Pins::shortcut_keys; } ? ButtonOrder::pocket
            : requires { Pins::page_key; } ? ButtonOrder::cancel_first_page
                                           : ButtonOrder::cancel_first> navigation_{};
        inline static unsigned previous_{};
        inline static int steps_{};
        static unsigned encoder_state() noexcept {
            return static_cast<unsigned>(pressed(Pins::encoder[0])) |
                   (static_cast<unsigned>(pressed(Pins::encoder[1])) << 1U);
        }
        static std::uint8_t mask(const auto& pins) noexcept {
            unsigned bits{};
            for (std::size_t i = 0; i < pins.size(); ++i) {
                if (pressed(pins[i])) {
                    bits |= 1U << i;
                }
            }
            return static_cast<std::uint8_t>(bits);
        }
    };

    struct Inputs {
        static void initialize() noexcept {
            if constexpr (requires { Pins::extra_switch; }) {
                stm32f4::configure<Io>(Pins::extra_switch, 0, 1);
            }
        }
        static void configure(std::uint8_t) noexcept {}
        static std::uint8_t read() noexcept {
            if constexpr (requires { Pins::extra_switch; }) {
                return pressed(Pins::extra_switch) ? 1 : 0;
            }
            return 0;
        }
        static void service(TimestampUs, bool) noexcept {}
        static void play(TimestampUs, std::uint32_t, DurationUs) noexcept {}
        static void stop() noexcept {}
    };
    struct Watchdog {
        static void mark(unsigned) noexcept {}
        static constexpr std::uint32_t resets() noexcept { return 0; }
        static constexpr std::uint32_t last_fault() noexcept { return 0; }
    };

    [[nodiscard]] static firmware::BoardInitResult initialize() noexcept {
        stm32f4::configure<Io>(Pins::power_button, 0, 1);
        return firmware::BoardInitResult::ok;
    }
    static TimestampUs now_us() noexcept { return TimestampUs{Io::now_us()}; }
    static bool power_button_pressed() noexcept { return pressed(Pins::power_button); }
    static std::int32_t battery_millivolts(const std::uint16_t raw) noexcept {
        return Pins::battery_millivolts(raw);
    }
    static afhds2a::TxId transmitter_id() noexcept {
        return {Io::read32(UID_BASE) ^ Io::read32(UID_BASE + 4U) ^ Io::read32(UID_BASE + 8U)};
    }
    static bool stack_intact() noexcept {
        return *static_cast<volatile std::uint32_t*>(&__stack_limit) == stack_marker;
    }
    static void power_off() noexcept {
        for (const auto pin : Pins::module_power) {
            stm32f4::output<Io>(pin, false);
        }
        for (const auto pin : Pins::module_signals) {
            stm32f4::configure<Io>(pin, 0);
        }
    }
    static void release_power() noexcept {
        power_off();
        Display::power_off();
        release_power_latch();
    }
    static void release_power_latch() noexcept {
        while (power_button_pressed()) {
            stm32f4::Watchdog<Io>::feed();
        }
        stm32f4::drive<Io>(Pins::power_hold, false);
    }

  private:
    static bool pressed(const stm32f4::Pin pin) noexcept { return !stm32f4::level<Io>(pin); }
};

} // namespace coretx::stm32f4
