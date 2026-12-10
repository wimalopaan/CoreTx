// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/application.hpp"
#include "boards/common/crsf_client.hpp"
#include "boards/common/eeprom24xx.hpp"
#include "boards/common/power_button.hpp"
#include "boards/common/sd_storage.hpp"
#include "boards/t12/driver.hpp"
#include "boards/t12/keys.hpp"
#include "platform/stm32f2/buzzer.hpp"
#include "platform/stm32f2/crsf.hpp"
#include "platform/stm32f2/i2c.hpp"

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

template <typename Io> struct Board {
    using Hardware = Driver<Io>;
    using EepromBus = stm32f2::GpioI2c<Io, eeprom_scl, eeprom_sda, eeprom_wp>;
    using EepromMemory = fw::Eeprom24xx<EepromBus, eeprom_address, eeprom_capacity>;
    static_assert(fw::models::memory_size <= EepromMemory::capacity);
    using Memory = std::conditional_t<fw::features::t12_sd_storage, fw::SdStorage, EepromMemory>;
    using Probe = std::conditional_t<fw::features::t12_sd_storage, fw::SdProbe,
                                     fw::FixedEepromProbe<EepromMemory>>;
    using Power = fw::PowerButton;
    using InternalRFModule = void;
    using CrsfModule = stm32f2::Crsf<Io, CrsfPins, fw::CrsfClient>;
    using ExternalRFModule = std::conditional_t<fw::features::crsf, CrsfModule, void>;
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
        [[nodiscard]] static bool active() noexcept {
            return snapshot_.keys != 0 || trim_buttons() != 0;
        }
    };
    struct Inputs {
        using Buzzer = stm32f2::DacBuzzer<Io, audio_output, audio_mute>;
        static void initialize() noexcept { Buzzer::initialize(); }
        static void configure(std::uint8_t) noexcept {}
        [[nodiscard]] static std::uint8_t read() noexcept { return snapshot_.binary_switches; }
        static void service(const TimestampUs now, const bool click) noexcept {
            Buzzer::service(now);
            if (click) {
                play(now, 2'200, 10'000_us);
            }
        }
        static void play(const TimestampUs now, const std::uint32_t hz,
                         const DurationUs duration) noexcept {
            Buzzer::play(now, hz, duration);
        }
        static void stop() noexcept { Buzzer::stop(); }
    };
    struct Display {
        static fw::LcdError initialize() noexcept {
            Hardware::lcd_initialize();
            return fw::LcdError::none;
        }
        [[nodiscard]] static constexpr ui::Framebuffer& framebuffer() noexcept { return frame_; }
        static void set_backlight(const bool enabled) noexcept {
            stm32f2::drive<Io>(backlight, enabled);
        }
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
    [[nodiscard]] static constexpr std::int32_t battery_millivolts(std::uint16_t raw) noexcept {
#ifdef CORETX_T12_BATTERY_OFFSET_MV
        return t12::battery_millivolts(raw, CORETX_T12_BATTERY_OFFSET_MV);
#else
        return t12::battery_millivolts(raw);
#endif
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
        if constexpr (fw::features::crsf) {
            ExternalRFModule::power_off();
        }
        stm32f2::drive<Io>(internal_power, false);
        stm32f2::drive<Io>(external_power, false);
    }
    static void release_power() noexcept { Hardware::power_off(); }

  private:
    inline static Snapshot snapshot_{};
    inline static Navigation navigation_{};
};

} // namespace coretx::t12
