// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f072/registers.hpp"

extern "C" [[noreturn]] void coretx_enter_rom_bootloader(std::uintptr_t vectors) noexcept;

namespace coretx::firmware::stm32f072 {

enum class BootloaderRequest : std::uint8_t { none, requested, error };

// Cold-start sampling uses the reset HSI clock, before application peripherals and IWDG.
template <typename Io> struct Bootloader {
    Bootloader() = delete;
    inline static constexpr std::uintptr_t address = 0x1FFFC800;

    [[nodiscard]] static bool cold_start() noexcept {
        const auto flags = Io::read(Rcc::csr);
        return ((flags & RCC_CSR_PORRSTF) != 0) &&
               ((flags & (RCC_CSR_IWDGRSTF | RCC_CSR_WWDGRSTF | RCC_CSR_SFTRSTF)) == 0);
    }
    [[nodiscard]] static bool software_dfu_supported() noexcept {
        return (Io::read(Flash::obr) & FLASH_OBR_IWDG_SW) != 0;
    }
    [[nodiscard]] static bool request_software_dfu() noexcept {
        return software_dfu_supported() && write_request(software_dfu_marker);
    }
    [[nodiscard]] static BootloaderRequest take_software_dfu() noexcept {
        Io::write(Rcc::apb1enr, Io::read(Rcc::apb1enr) | RCC_APB1ENR_PWREN);
        (void)Io::read(Rcc::apb1enr);
        if (Io::read(Rtc::bkp4r) != software_dfu_marker) {
            return BootloaderRequest::none;
        }
        if (!write_request(0)) {
            return BootloaderRequest::error;
        }
        constexpr auto reset_mask =
            RCC_CSR_SFTRSTF | RCC_CSR_PORRSTF | RCC_CSR_IWDGRSTF | RCC_CSR_WWDGRSTF;
        return ((Io::read(Rcc::csr) & reset_mask) == RCC_CSR_SFTRSTF) && software_dfu_supported()
                   ? BootloaderRequest::requested
                   : BootloaderRequest::none;
    }
    static void start_sampling() noexcept {
        Io::write(Systick::ctrl, 0);
        Io::write(Systick::load, 8'000U - 1U);
        Io::write(Systick::val, 0);
        Io::write(Systick::ctrl, SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk);
    }
    [[nodiscard]] static bool wait_tick() noexcept {
        return wait_for<Io>(Systick::ctrl, SysTick_CTRL_COUNTFLAG_Msk, SysTick_CTRL_COUNTFLAG_Msk,
                            ready_timeout);
    }
    static void stop_sampling() noexcept {
        Io::write(Systick::ctrl, 0);
        Io::write(Systick::val, 0);
        Io::write(Scb::icsr, SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk);
    }
    // Interrupts must be masked by the caller until the assembly handoff.
    [[nodiscard]] static bool prepare() noexcept {
        const auto stack = Io::read(address);
        const auto entry = Io::read(address + 4U);
        if ((stack <= SRAM_BASE) || (stack > (SRAM_BASE + 16'384U)) || ((stack & 7U) != 0) ||
            ((entry & 1U) == 0) || (entry < address) || (entry >= 0x1FFFF800U)) {
            return false;
        }
        stop_sampling();
        Io::write(Rcc::cr, Io::read(Rcc::cr) | RCC_CR_HSION);
        if (!wait_for<Io>(Rcc::cr, RCC_CR_HSIRDY, RCC_CR_HSIRDY, ready_timeout)) {
            return false;
        }
        Io::write(Rcc::cfgr, 0);
        if (!wait_for<Io>(Rcc::cfgr, RCC_CFGR_SWS, RCC_CFGR_SWS_HSI, ready_timeout)) {
            return false;
        }
        Io::write(Rcc::cr, Io::read(Rcc::cr) & ~std::uint32_t{RCC_CR_HSEON | RCC_CR_PLLON |
                                                              RCC_CR_CSSON | RCC_CR_HSEBYP});
        if (!wait_for<Io>(Rcc::cr, RCC_CR_HSERDY | RCC_CR_PLLRDY, 0, ready_timeout)) {
            return false;
        }
        Io::write(Flash::acr, 0);
        Io::write(Rcc::cfgr2, 0);
        Io::write(Rcc::cir, 0);
        Io::write(Rcc::apb1enr, 0);
        Io::write(Rcc::apb2enr, RCC_APB2ENR_SYSCFGEN);
        (void)Io::read(Rcc::apb2enr);
        // Reset USB pins without resetting GPIOB/PB15 or the RF power-off outputs.
        Io::write(Rcc::ahbrstr, RCC_AHBRSTR_GPIOARST);
        Io::write(Rcc::ahbrstr, 0);
        Io::write(Nvic::icer, 0xFFFFFFFFU);
        Io::write(Nvic::icpr, 0xFFFFFFFFU);
        Io::write(Syscfg::cfgr1, (Io::read(Syscfg::cfgr1) & ~std::uint32_t{SYSCFG_CFGR1_MEM_MODE}) |
                                     SYSCFG_CFGR1_MEM_MODE_0);
        Io::barrier();
        return true;
    }

  private:
    static constexpr std::uint32_t software_dfu_marker = 0x44465531;

    [[nodiscard]] static bool write_request(const std::uint32_t value) noexcept {
        const auto power = Io::read(Pwr::cr);
        Io::write(Pwr::cr, power | PWR_CR_DBP);
        if (!wait_for<Io>(Pwr::cr, PWR_CR_DBP, PWR_CR_DBP, ready_timeout)) {
            Io::write(Pwr::cr, power);
            return false;
        }
        Io::write(Rtc::bkp4r, value);
        const bool written = Io::read(Rtc::bkp4r) == value;
        Io::write(Pwr::cr, power);
        return written;
    }
};

} // namespace coretx::firmware::stm32f072
