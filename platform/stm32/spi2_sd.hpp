// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

namespace coretx::stm32 {

template <typename Io, std::uint32_t ClockHz> struct Spi2SdBus {
    static void initialize() noexcept {
        constexpr auto gpio_clocks = RCC_BASE + offsetof(RCC_TypeDef, AHB1ENR);
        constexpr auto spi_clocks = RCC_BASE + offsetof(RCC_TypeDef, APB1ENR);
        modify(gpio_clocks, 0, RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIODEN);
        (void)Io::read32(gpio_clocks);
        // T12, X9E and Pocket: PB12 CS, PB13..15 SPI2 (AF5), PD9 active-low detect.
        field(GPIOD_BASE, offsetof(GPIO_TypeDef, PUPDR), detect_pin, 1);
        field(GPIOD_BASE, offsetof(GPIO_TypeDef, MODER), detect_pin, 0);
        select(false);
        modify(GPIOB_BASE + offsetof(GPIO_TypeDef, OTYPER), 0xFU << select_pin, 0);
        field(GPIOB_BASE, offsetof(GPIO_TypeDef, OSPEEDR), select_pin, 0);
        field(GPIOB_BASE, offsetof(GPIO_TypeDef, PUPDR), select_pin, 0);
        field(GPIOB_BASE, offsetof(GPIO_TypeDef, MODER), select_pin, 1);
        for (unsigned pin = 13; pin <= 15; ++pin) {
            field(GPIOB_BASE, offsetof(GPIO_TypeDef, OSPEEDR), pin, 1);
            field(GPIOB_BASE, offsetof(GPIO_TypeDef, PUPDR), pin, 1);
            const auto shift = (pin - 8U) * 4U;
            modify(GPIOB_BASE + offsetof(GPIO_TypeDef, AFR) + sizeof(std::uint32_t),
                   15U << shift, 5U << shift);
            field(GPIOB_BASE, offsetof(GPIO_TypeDef, MODER), pin, 2);
        }
        modify(spi_clocks, 0, RCC_APB1ENR_SPI2EN);
        (void)Io::read32(spi_clocks);
        speed(divider_for(400'000U));
    }
    static void fast() noexcept { speed(divider_for(2'000'000U)); }
    static void select(const bool selected) noexcept {
        Io::write32(GPIOB_BASE + offsetof(GPIO_TypeDef, BSRR),
                    1U << (select_pin + (selected ? 16U : 0U)));
    }
    [[nodiscard]] static bool present() noexcept {
        return (Io::read32(GPIOD_BASE + offsetof(GPIO_TypeDef, IDR)) & (1U << detect_pin)) == 0;
    }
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
    inline static constexpr unsigned select_pin = 12, detect_pin = 9;
    inline static constexpr auto control = SPI2_BASE + offsetof(SPI_TypeDef, CR1);
    inline static constexpr auto status = SPI2_BASE + offsetof(SPI_TypeDef, SR);
    inline static constexpr auto data = SPI2_BASE + offsetof(SPI_TypeDef, DR);

    static constexpr unsigned divider_for(const std::uint32_t maximum_hz) noexcept {
        unsigned setting{};
        while (setting < 7U && ClockHz > (maximum_hz << (setting + 1U))) {
            ++setting;
        }
        return setting;
    }

    static void modify(const std::uintptr_t address, const std::uint32_t clear,
                       const std::uint32_t set) noexcept {
        Io::write32(address, (Io::read32(address) & ~clear) | set);
    }
    static void field(const std::uintptr_t gpio, const std::size_t offset, const unsigned pin,
                      const std::uint32_t value) noexcept {
        const auto shift = pin * 2U;
        modify(gpio + offset, 3U << shift, value << shift);
    }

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

} // namespace coretx::stm32
