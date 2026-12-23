// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/eeprom24xx.hpp"
#include "boards/common/sd_storage.hpp"
#include "boards/common/crsf_modules.hpp"
#if CORETX_CRSF
#include "boards/common/crsf_client.hpp"
#include "platform/stm32f4/crsf.hpp"
#include "platform/stm32f4/crsf_full_duplex.hpp"
#endif
#include "boards/x9e/hardware.hpp"
#include "boards/x9e/top_lcd.hpp"
#include "platform/stm32f4/dac_tone.hpp"
#include "platform/stm32f4/i2c.hpp"

namespace coretx::x9e {
template <typename Io> struct Board : stm32f4::Board<Io, Hardware> {
    using Base = stm32f4::Board<Io, Hardware>;
    using TopDisplay = TopLcd<Io, Hardware>;
    using EepromBus = stm32f4::GpioI2c<Io, Hardware::eeprom_scl, Hardware::eeprom_sda,
                                      Hardware::eeprom_wp>;
    using EepromMemory = firmware::Eeprom24xx<EepromBus, Hardware::eeprom_address,
                                              Hardware::eeprom_capacity>;
    static_assert(firmware::models::memory_size == EepromMemory::capacity);
    static_assert(Hardware::additional_switches.size() == digital_input_count);
    static constexpr InputSetup input_defaults() noexcept { return x9e_input_defaults(); }
    using Memory = std::conditional_t<firmware::features::sd_storage, firmware::SdStorage,
                                      EepromMemory>;
    using Probe = std::conditional_t<firmware::features::sd_storage, firmware::SdProbe,
                                     firmware::FixedEepromProbe<EepromMemory>>;

#if CORETX_CRSF
    using ExternalRFModule = stm32f4::Crsf<Io, Hardware, firmware::CrsfClient,
                                          (CORETX_MULTI_CRSF != 0)>;
    using SecondDiscoveryClient = stm32f4::CrsfDiscovery;
    using SecondExternalRFModule =
        stm32f4::CrsfFullDuplex<Io, Hardware, SecondDiscoveryClient, firmware::CrsfClient,
                                stm32f4::CrsfUsart6, stm32f4::discovery_client<1>()>;
    using ThirdDiscoveryClient = SecondDiscoveryClient;
    using ThirdExternalRFModule =
        stm32f4::CrsfFullDuplex<Io, Hardware, ThirdDiscoveryClient, firmware::CrsfClient,
                                stm32f4::CrsfUsart3, stm32f4::discovery_client<2>()>;
    inline static constexpr char second_crsf_label[] = "BT";
    inline static constexpr char third_crsf_label[] = "P12";
    using CrsfModules = std::tuple<
        firmware::CrsfModule<ExternalRFModule, &InputSetup::external_module, &InputSetup::crsf_baud>,
        firmware::CrsfModule<SecondExternalRFModule, &InputSetup::crsf2_enabled,
                             &InputSetup::crsf2_baud, second_crsf_label>,
        firmware::CrsfModule<ThirdExternalRFModule, &InputSetup::crsf3_enabled,
                             &InputSetup::crsf3_baud, third_crsf_label>>;
    static void power_off() noexcept {
        firmware::power_off_crsf_modules<firmware::ActiveCrsfModules<Board>>();
        Base::power_off();
    }
#endif
    static void release_power() noexcept {
#if CORETX_CRSF
        firmware::power_off_crsf_modules<firmware::ActiveCrsfModules<Board>>();
#endif
        TopDisplay::power_off();
        Base::release_power();
    }

    struct Inputs : Base::Inputs {
        using Sound = stm32f4::DacTone<Io, Hardware::speaker>;
        static void initialize() noexcept {
            Base::Inputs::initialize();
            for (const auto& sw : Hardware::additional_switches) {
                stm32f4::configure<Io>(sw.high, 0, 1);
                if (sw.three_position) {
                    stm32f4::configure<Io>(sw.low, 0, 1);
                }
            }
            Sound::initialize();
            volume_error_ = initialize_volume();
        }
        static std::uint32_t read() noexcept {
            std::uint32_t contacts{};
            for (std::size_t i{}; i < Hardware::additional_switches.size(); ++i) {
                const auto& sw = Hardware::additional_switches[i];
                const auto bits = (!stm32f4::level<Io>(sw.high) ? 1U : 0U) |
                                  (sw.three_position && !stm32f4::level<Io>(sw.low) ? 2U : 0U);
                contacts |= bits << (2U * i);
            }
            return contacts;
        }
        static void service(const TimestampUs now, const bool click,
                            const firmware::ClickTone tone = firmware::ClickTone::control) noexcept {
            Sound::service(now);
            if (click) {
                play(now, tone == firmware::ClickTone::multiswitch ? 1'100U : 2'200U,
                     DurationUs{10'000});
            }
        }
        static void play(const TimestampUs now, const std::uint32_t hz,
                         const DurationUs duration) noexcept {
            if (volume_error_ == firmware::I2cError::none) {
                Sound::play(now, hz, duration);
            }
        }
        static void stop() noexcept { Sound::stop(); }
        static firmware::I2cError volume_error() noexcept { return volume_error_; }

      private:
        static firmware::I2cError initialize_volume() noexcept {
            using Error = firmware::I2cError;
            // This runs before application storage takes ownership of the shared bus.
            EepromBus::initialize();
            if (const auto error = EepromBus::start(); error != Error::none) {
                return error;
            }
            auto error = EepromBus::send(Hardware::volume_address << 1U);
            if (error == Error::none) {
                error = EepromBus::send(0); // CAT5137 volatile wiper register.
            }
            if (error == Error::none) {
                error = EepromBus::send(64);
            }
            const auto stop_error = EepromBus::stop();
            return error == Error::none ? stop_error : error;
        }
        inline static firmware::I2cError volume_error_{firmware::I2cError::invalid_request};
    };
};
} // namespace coretx::x9e
