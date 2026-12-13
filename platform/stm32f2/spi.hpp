// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f2/gpio.hpp"

namespace coretx::stm32f2 {

template <typename Io, typename Pins> struct Spi2SdBus {
    static void initialize() noexcept {
        input<Io>(Pins::detect);
        output<Io>(Pins::select, true);
        for (const auto pin : Pins::spi) {
            modify<Io>(gpio(pin) + registers::gpio_otyper, GPIO_OTYPER_OT0 << pin.number, 0);
            modify<Io>(gpio(pin) + registers::gpio_ospeedr, GPIO_OSPEEDR_OSPEED0 << (pin.number * 2U),
                       GPIO_OSPEEDR_OSPEED0_1 << (pin.number * 2U));
            modify<Io>(gpio(pin) + registers::gpio_pupdr, GPIO_PUPDR_PUPD0 << (pin.number * 2U),
                       GPIO_PUPDR_PUPD0_0 << (pin.number * 2U));
            const auto shift = (pin.number % 8U) * 4U;
            const auto af = gpio(pin) + (pin.number < 8 ? registers::gpio_afrl : registers::gpio_afrh);
            constexpr auto spi_alternate_function = 5U;
            modify<Io>(af, GPIO_AFRL_AFSEL0 << shift, spi_alternate_function << shift);
            mode<Io>(pin, GPIO_MODER_MODER0_1);
        }
        modify<Io>(registers::rcc_apb1enr, 0, RCC_APB1ENR_SPI2EN);
        static_cast<void>(Io::read32(registers::rcc_apb1enr));
        speed(5); // 16 MHz / 64 for card initialization.
    }
    static void fast() noexcept { speed(2); } // 2 MHz data transfers.
    static void select(const bool selected) noexcept { drive<Io>(Pins::select, !selected); }
    [[nodiscard]] static bool present() noexcept { return !level<Io>(Pins::detect); }
    [[nodiscard]] static std::uint32_t now_us() noexcept { return Io::now_us(); }

    static bool exchange(const std::uint8_t byte, std::uint8_t& answer) noexcept {
        if (!wait(SPI_SR_TXE)) {
            return false;
        }
        Io::write8(data, byte);
        if (!wait(SPI_SR_RXNE)) {
            return false;
        }
        answer = Io::read8(data);
        return true;
    }

  private:
    inline static constexpr auto control = SPI2_BASE + offsetof(SPI_TypeDef, CR1);
    inline static constexpr auto status = SPI2_BASE + offsetof(SPI_TypeDef, SR);
    inline static constexpr auto data = SPI2_BASE + offsetof(SPI_TypeDef, DR);

    static void speed(const unsigned divider) noexcept {
        Io::write32(control, 0);
        Io::write32(control, SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_SPE |
                    (divider << SPI_CR1_BR_Pos) | SPI_CR1_MSTR);
    }
    [[nodiscard]] static bool wait(const std::uint32_t mask) noexcept {
        const auto start = now_us();
        do {
            if (Io::read32(status) & mask) {
                return true;
            }
        } while (now_us() - start < 2'000U);
        return false;
    }
};

} // namespace coretx::stm32f2
