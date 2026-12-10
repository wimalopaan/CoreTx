// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/application.hpp"
#include "boards/i6s/power.hpp"
#include "boards/t12/driver.hpp"
#include "boards/t12/eeprom.hpp"
#include "boards/t12/sd_storage.hpp"

extern "C" std::uint32_t __stack_limit;

namespace coretx::t12 {
namespace fw = coretx::firmware;
using coretx::literals::operator""_us;

[[nodiscard]] constexpr std::array<std::uint16_t, fw::battery_index + 1>
stock_samples(const Snapshot& sample) noexcept {
    const auto position = [&](const std::size_t i) -> std::uint16_t {
        return sample.switch_contacts[i] == 1 ? 4095 : sample.switch_contacts[i] == 2 ? 0 : 2048;
    };
    // Shared diagnostics use RH/RV/LV/LH and reverse the first two raw values.
    return {static_cast<std::uint16_t>(4095 - sample.adc[3]),
            sample.adc[2],
            sample.adc[1],
            static_cast<std::uint16_t>(4095 - sample.adc[0]),
            position(0),
            position(1),
            sample.adc[4],
            sample.adc[5],
            position(2),
            position(3),
            sample.adc[6]};
}

[[nodiscard]] constexpr std::uint8_t trim_buttons(const std::uint8_t sample) noexcept {
    return static_cast<std::uint8_t>(((sample & 0x03U) << 6U) | ((sample & 0x0CU) << 2U) |
                                     ((sample & 0x30U) >> 2U) | ((sample & 0xC0U) >> 6U));
}

class Navigation {
  public:
    [[nodiscard]] constexpr fw::Key service(const TimestampUs now, const std::uint8_t buttons,
                                            const std::uint8_t trims) noexcept {
        if (buttons != candidate_ || trims != trim_candidate_) {
            if (buttons != candidate_) {
                candidate_ = buttons;
                changed_ = now;
                if (std::popcount(buttons) > 1) {
                    suppressed_ = true;
                }
            }
            if (trims != trim_candidate_) {
                trim_candidate_ = trims;
                trim_changed_ = now;
            }
        }
        if ((now - trim_changed_) >= 20'000_us) {
            trims_ = trim_candidate_;
        }
        if ((now - changed_) < 20'000_us) {
            return fw::Key::none;
        }
        if (suppressed_) {
            if (buttons == 0) {
                suppressed_ = false;
                held_ = 0;
            }
            return fw::Key::none;
        }
        if (buttons != held_) {
            const auto released = held_;
            const bool short_press = !long_sent_ && buttons == 0;
            held_ = buttons;
            pressed_ = repeated_ = now;
            long_sent_ = false;
            if (short_press && released == 1) {
                return fw::Key::cancel;
            }
            if (short_press && released == 2) {
                return fw::Key::ok;
            }
            return direction();
        }
        if (!long_sent_ && (held_ == 1 || held_ == 2) && (now - pressed_) >= 800'000_us) {
            long_sent_ = true;
            return held_ == 1 ? fw::Key::cancel_long : fw::Key::ok_long;
        }
        if ((now - pressed_) >= 400'000_us && (now - repeated_) >= 100'000_us) {
            repeated_ = now;
            return direction();
        }
        return fw::Key::none;
    }

    [[nodiscard]] constexpr bool ok_held() const noexcept {
        return held_ == 2 && candidate_ == 2 && !suppressed_;
    }
    [[nodiscard]] constexpr std::uint8_t trims() const noexcept {
        return trim_buttons(static_cast<std::uint8_t>(trims_ & trim_candidate_));
    }

  private:
    [[nodiscard]] constexpr fw::Key direction() const noexcept {
        switch (held_) {
        case 4:
        case 16:
            return fw::Key::up;
        case 8:
        case 32:
            return fw::Key::down;
        default:
            return fw::Key::none;
        }
    }
    TimestampUs changed_{}, trim_changed_{}, pressed_{}, repeated_{};
    std::uint8_t candidate_{}, held_{}, trim_candidate_{}, trims_{};
    bool long_sent_{}, suppressed_{};
};

template <typename Io> struct Board {
    using Hardware = Driver<Io>;
    using EepromMemory = Eeprom<EepromBus<Io>>;
    using Memory = std::conditional_t<fw::features::t12_sd_storage, SdStorage, EepromMemory>;
    using Probe = std::conditional_t<fw::features::t12_sd_storage, SdProbe,
                                     EepromProbe<EepromMemory>>;
    using Power = fw::i6s::PowerButton;
    using InternalRFModule = void;
    using ExternalRFModule = void;
    using Radio = void;
    inline static constexpr auto name = "Jumper T12";
    inline static constexpr bool sb_three_position = true;
    inline static constexpr std::uint32_t stack_marker = 0xC012A5F2;

    [[nodiscard]] static constexpr InputSetup input_defaults() noexcept {
        InputSetup setup{sb_three_position};
        setup.modes[0] = setup.modes[3] = InputMode::three_position;
        setup.set_digital_mode(0, DigitalInputMode::two_position);
        setup.set_digital_mode(1, DigitalInputMode::two_position);
        setup.external_module = false;
        return setup;
    }

    struct Adc {
        static fw::AdcError initialize() noexcept {
            Hardware::initialize_inputs();
            return fw::AdcError::none;
        }
        static fw::AdcError set_extended(bool enabled) noexcept {
            return enabled ? fw::AdcError::sequence : fw::AdcError::none;
        }
        [[nodiscard]] static fw::ScanEvent service(const TimestampUs now) noexcept {
            if (sampled_ && (now - last_sample_) < 5'000_us) {
                return fw::ScanEvent::pending;
            }
            last_sample_ = now;
            sampled_ = true;
            if (!Hardware::sample(snapshot_)) {
                error_ = fw::AdcError::timeout;
                return fw::ScanEvent::failed;
            }
            if (std::ranges::find(snapshot_.switch_contacts, 3) !=
                snapshot_.switch_contacts.end()) {
                error_ = fw::AdcError::sequence;
                return fw::ScanEvent::failed;
            }
            samples_ = stock_samples(snapshot_);
            error_ = fw::AdcError::none;
            return fw::ScanEvent::complete;
        }
        [[nodiscard]] static fw::AdcError error() noexcept { return error_; }
        [[nodiscard]] static const auto& samples() noexcept { return samples_; }

      private:
        inline static decltype(stock_samples(Snapshot{})) samples_{};
        inline static TimestampUs last_sample_{};
        inline static fw::AdcError error_{};
        inline static bool sampled_{};
    };

    struct Keys {
        static void initialize() noexcept { navigation_ = {}; }
        [[nodiscard]] static fw::Key service(const TimestampUs now) noexcept {
            return navigation_.service(now, snapshot_.keys, snapshot_.trims);
        }
        [[nodiscard]] static bool ok_held() noexcept { return navigation_.ok_held(); }
        [[nodiscard]] static std::uint8_t trim_buttons() noexcept { return navigation_.trims(); }
    };
    struct Inputs {
        static void initialize() noexcept {}
        static void configure(std::uint8_t) noexcept {}
        [[nodiscard]] static std::uint8_t read() noexcept { return snapshot_.binary_switches; }
        static void service(TimestampUs, bool) noexcept {}
        static void play(TimestampUs, std::uint32_t, DurationUs) noexcept {}
        static void stop() noexcept {}
    };
    struct Display {
        static fw::LcdError initialize() noexcept {
            Hardware::lcd_initialize();
            return fw::LcdError::none;
        }
        [[nodiscard]] static constexpr ui::Framebuffer& framebuffer() noexcept { return frame_; }
        static void begin_frame() noexcept { page_ = 0; }
        [[nodiscard]] static bool busy() noexcept { return page_ < 8; }
        static fw::LcdError service() noexcept {
            if (busy()) {
                Hardware::lcd_page(frame_, page_++);
            }
            return fw::LcdError::none;
        }

      private:
        inline static ui::Framebuffer frame_{};
        inline static std::size_t page_{8};
    };
    struct Watchdog {
        static void mark(unsigned) noexcept {}
        static constexpr std::uint32_t resets() noexcept { return 0; }
        static constexpr std::uint32_t last_fault() noexcept { return 0; }
    };

    static fw::stm32f072::HardwareError initialize() noexcept {
        return fw::stm32f072::HardwareError::none;
    }
    [[nodiscard]] static TimestampUs now_us() noexcept { return TimestampUs{Io::now_us()}; }
    [[nodiscard]] static afhds2a::TxId transmitter_id() noexcept {
        return {Io::read32(0x1FFF7A10U) ^ Io::read32(0x1FFF7A14U) ^ Io::read32(0x1FFF7A18U)};
    }
    [[nodiscard]] static bool stack_intact() noexcept {
        return *static_cast<volatile std::uint32_t*>(&__stack_limit) == stack_marker;
    }
    [[nodiscard]] static bool power_button_pressed() noexcept {
        return !stm32f2::level<Io>(power_switch);
    }
    static void power_off() noexcept {
        stm32f2::drive<Io>(internal_power, false);
        stm32f2::drive<Io>(external_power, false);
    }
    static void release_power() noexcept { Hardware::power_off(); }

  private:
    inline static Snapshot snapshot_{};
    inline static Navigation navigation_{};
};

} // namespace coretx::t12
