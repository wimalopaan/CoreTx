// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/eeprom24xx.hpp"
#include "boards/common/sd_storage.hpp"
#include "boards/pocket/hardware.hpp"
#include "platform/stm32f4/i2c.hpp"
#if CORETX_CRSF
#include "boards/common/crsf_modules.hpp"
#include "platform/stm32f4/crsf.hpp"
#include "platform/stm32f4/crsf_full_duplex.hpp"
#endif

namespace coretx::f4_sender {
using Hardware = pocket::Hardware;
template <typename Io> struct Board : firmware::f4::Board<Io, Hardware> {
    using Base = firmware::f4::Board<Io, Hardware>;
    using Memory = std::conditional_t<firmware::features::sd_storage, firmware::SdStorage,
                                      typename Base::Memory>;
    using Probe = std::conditional_t<firmware::features::sd_storage, firmware::SdProbe,
                                     typename Base::Probe>;

    static firmware::stm32f072::HardwareError initialize() noexcept {
        const auto error = Base::initialize();
        if constexpr (!firmware::features::sd_storage) {
            if (error == firmware::stm32f072::HardwareError::none) {
                Eeprom::initialize();
                Eeprom::probe();
            }
        }
        return error;
    }
    struct EepromDashboardProbe {
        static auto state() noexcept { return Eeprom::state(); }
        static auto error() noexcept { return Eeprom::error(); }
        static auto acknowledged() noexcept { return Eeprom::acknowledged(); }
    };
    using DashboardProbe = std::conditional_t<firmware::features::sd_storage, Probe,
                                              EepromDashboardProbe>;

#if CORETX_CRSF
    using ExternalRFModule = stm32f4::Crsf<Io, Hardware, firmware::CrsfClient,
                                          (CORETX_MULTI_CRSF != 0)>;
#if CORETX_MULTI_CRSF
    struct InternalPort : stm32f4::CrsfUsart1 {
        template <typename PortIo, typename Pins> static void power_off() noexcept {
            stm32f4::output<PortIo>(Pins::internal_module_power, false);
            stm32f4::output<PortIo>(Pins::internal_module_boot, false);
        }
        template <typename PortIo, typename Pins> static void power_on() noexcept {
            stm32f4::drive<PortIo>(Pins::internal_module_power, true);
        }
    };
    using InternalCrsfModule = stm32f4::CrsfFullDuplex<Io, Hardware, stm32f4::CrsfDiscovery,
                                                      firmware::CrsfClient, InternalPort,
                                                      stm32f4::ccm_discovery<1>()>;
    inline static constexpr char internal_crsf_label[] = "ELRS";
    using CrsfModules = std::tuple<
        firmware::CrsfModule<ExternalRFModule, &InputSetup::external_module, &InputSetup::crsf_baud>,
        firmware::CrsfModule<InternalCrsfModule, &InputSetup::crsf2_enabled,
                             &InputSetup::crsf2_baud, internal_crsf_label>>;
#endif
    static void power_off() noexcept {
        firmware::power_off_crsf_modules<firmware::ActiveCrsfModules<Board>>();
        Base::power_off();
    }
    static void release_power() noexcept {
        firmware::power_off_crsf_modules<firmware::ActiveCrsfModules<Board>>();
        Base::release_power();
    }
#endif

  private:
    using EepromBus = stm32f4::GpioI2c<Io, Hardware::eeprom_scl, Hardware::eeprom_sda,
                                      Hardware::eeprom_wp, true>;
    using Eeprom = firmware::Eeprom24xx<EepromBus, Hardware::eeprom_address, 32 * 1024>;
};
} // namespace coretx::f4_sender
