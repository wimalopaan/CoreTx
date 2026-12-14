// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/driver_types.hpp"
#include "coretx/ui/ui.hpp"
#include "platform/stm32f4/gpio.hpp"

#include <bit>
#include <cstring>

namespace coretx::stm32f4 {

template <typename Io, typename Pins> struct Lcd {
    using Error = firmware::LcdError;
    static_assert(Pins::lcd_width == ui::Framebuffer::width);
    static Error initialize() noexcept {
        output<Io>(Pins::lcd_cs, true);
        output<Io>(Pins::lcd_a0, false);
        output<Io>(Pins::lcd_reset, false);
        for (const auto pin : Pins::backlights) {
            output<Io>(pin, false);
        }
        constexpr auto clock = RCC_BASE + offsetof(RCC_TypeDef, APB1ENR);
        modify<Io>(clock, 0, RCC_APB1ENR_SPI3EN);
        (void)Io::read32(clock);
        Io::write32(SPI3_BASE + offsetof(SPI_TypeDef, CR1),
                    SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_CPOL | SPI_CR1_CPHA |
                    SPI_CR1_BIDIMODE | SPI_CR1_BIDIOE | SPI_CR1_BR_0 | SPI_CR1_SPE);
        alternate<Io>(Pins::lcd_clock, 6);
        alternate<Io>(Pins::lcd_data, 6);
        Io::delay_us(Pins::lcd_reset_us);
        drive<Io>(Pins::lcd_reset, true);
        Io::delay_us(Pins::lcd_start_us);
        if (!command(0xAE)) {
            return Error::not_initialized;
        }
        for (const auto byte : Pins::lcd_commands) {
            if (!command(byte)) {
                return Error::not_initialized;
            }
            if constexpr (Pins::lcd_width == 212) {
                if (byte == 0x2F) {
                    Io::delay_us(20'000);
                }
            }
        }
        first_frame_ = true;
        next_ = rows;
        pending_ = 0;
        if constexpr (requires { Pins::primary_backlight; }) {
            set_backlight(true);
        }
        return Error::none;
    }

    [[nodiscard]] static constexpr ui::Framebuffer& framebuffer() noexcept { return frame_; }
    static void begin_frame() noexcept {
        if constexpr (Pins::lcd_width == 128) {
            next_ = 0;
        } else {
            const auto& pixels = frame_.bytes();
            for (unsigned band = 0; band < rows / 4U; ++band) {
                const auto offset = band * Pins::lcd_width;
                const auto* const current = pixels.data() + offset;
                auto* const previous = shadow_.data() + offset;
                if (!first_frame_ && std::memcmp(current, previous, Pins::lcd_width) == 0) {
                    continue;
                }
                unsigned changed = first_frame_ ? 0xFFU : 0U;
                for (int x = 0; x < Pins::lcd_width; ++x) {
                    changed |= static_cast<unsigned>(current[x] ^ previous[x]);
                    previous[x] = current[x];
                }
                for (unsigned pair = 0; pair < 4; ++pair) {
                    if ((changed & (3U << (pair * 2U))) != 0) {
                        pending_ |= 1U << (band * 4U + pair);
                    }
                }
            }
        }
    }
    [[nodiscard]] static bool busy() noexcept {
        if constexpr (Pins::lcd_width == 128) {
            return next_ < rows;
        } else {
            return pending_ != 0;
        }
    }

    static Error service() noexcept {
        if (!busy()) {
            return Error::none;
        }
        if constexpr (Pins::lcd_width == 128) {
            if (!send_row(next_++)) {
                return Error::not_initialized;
            }
        } else {
            for (unsigned i = 0; i < 2 && pending_ != 0; ++i) {
                const auto row = static_cast<unsigned>(std::countr_zero(pending_));
                if (!send_row(row)) {
                    return Error::not_initialized;
                }
                pending_ &= ~(1U << row);
            }
        }
        if (!busy() && first_frame_) {
            first_frame_ = false;
            if (!command(0xAF)) {
                return Error::not_initialized;
            }
            Io::delay_us(20'000);
        }
        return Error::none;
    }

    static void set_backlight(const bool enabled) noexcept {
        if constexpr (requires { Pins::primary_backlight; }) {
            drive<Io>(Pins::primary_backlight, enabled);
        } else {
            for (const auto pin : Pins::backlights) {
                drive<Io>(pin, enabled);
            }
        }
    }
    static void power_off() noexcept {
        set_backlight(false);
        (void)command(0xAE);
        Io::delay_us(3'000);
    }

  private:
    inline static constexpr auto status = SPI3_BASE + offsetof(SPI_TypeDef, SR);
    inline static constexpr unsigned rows = Pins::lcd_width == 128 ? 8 : 32;
    inline static constinit ui::Framebuffer frame_{};
    inline static std::array<std::uint8_t, Pins::lcd_width == 128 ? 0 : Pins::lcd_width * 8>
        shadow_{};
    inline static std::uint32_t pending_{};
    inline static unsigned next_{rows};
    inline static bool first_frame_{true};

    static bool send_row(const unsigned row) noexcept {
        if constexpr (Pins::lcd_width == 128) {
            if (!command(0x10) || !command(static_cast<std::uint8_t>(0xB0U | row)) ||
                !command(0)) {
                return false;
            }
        } else {
            if (!command(0) || !command(0x10) ||
                !command(static_cast<std::uint8_t>(0x60U | (row & 15U))) ||
                !command(static_cast<std::uint8_t>(0x70U | (row >> 4U)))) {
                return false;
            }
        }
        drive<Io>(Pins::lcd_a0, true);
        drive<Io>(Pins::lcd_cs, false);
        bool ok = true;
        for (int column = 0; column < Pins::lcd_width && ok; ++column) {
            if constexpr (Pins::lcd_width == 128) {
                ok = write(frame_.bytes()[row * 128U + static_cast<unsigned>(column)]);
            } else {
                const auto index = row / 4U * Pins::lcd_width + static_cast<unsigned>(column);
                const auto pair = (static_cast<unsigned>(shadow_[index]) >> (row % 4U * 2U)) & 3U;
                const auto data = ((pair & 1U) != 0 ? 0x0FU : 0U) |
                                  ((pair & 2U) != 0 ? 0xF0U : 0U);
                ok = write(static_cast<std::uint8_t>(data));
            }
        }
        return finish() && ok;
    }

    static bool write(const std::uint8_t byte) noexcept {
        if (!wait_for<Io>(status, SPI_SR_TXE, SPI_SR_TXE)) {
            return false;
        }
        Io::write8(SPI3_BASE + offsetof(SPI_TypeDef, DR), byte);
        return true;
    }
    static bool finish() noexcept {
        const auto sent = wait_for<Io>(status, SPI_SR_TXE | SPI_SR_BSY, SPI_SR_TXE);
        drive<Io>(Pins::lcd_cs, true);
        return sent;
    }
    static bool command(const std::uint8_t byte) noexcept {
        drive<Io>(Pins::lcd_a0, false);
        drive<Io>(Pins::lcd_cs, false);
        const auto queued = write(byte);
        return finish() && queued;
    }
};

} // namespace coretx::stm32f4
