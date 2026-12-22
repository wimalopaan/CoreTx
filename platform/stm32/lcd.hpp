// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/driver_types.hpp"
#include "coretx/ui/ui.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace coretx::stm32 {

// Include the target's CMSIS and GPIO definitions before this driver.
template <typename Io, typename Pins> class SpiLcd {
  public:
    using Error = firmware::LcdError;
    static constexpr auto width = static_cast<std::size_t>(Pins::lcd_width);
    static_assert(width == ui::Framebuffer::width && ui::Framebuffer::height == 64);
    static_assert(width == 128 || width == 212);

    static Error initialize() noexcept {
        error_ = Error::not_initialized;
        pending_ = 0;
        active_ = settling_ = false;
        first_frame_ = true;
        output<Io>(Pins::lcd_cs, true);
        output<Io>(Pins::lcd_a0, false);
        output<Io>(Pins::lcd_reset, false);
        for (const auto pin : Pins::backlights) {
            output<Io>(pin, false);
        }
        enable_clock(offsetof(RCC_TypeDef, APB1ENR), RCC_APB1ENR_SPI3EN);
        enable_clock(offsetof(RCC_TypeDef, AHB1ENR), RCC_AHB1ENR_DMA1EN);
        if (!stop_dma()) {
            return error_ = Error::timeout;
        }
        Io::write32(DMA1_Stream7_BASE + offsetof(DMA_Stream_TypeDef, FCR), 0);
        Io::write32(DMA1_Stream7_BASE + offsetof(DMA_Stream_TypeDef, PAR), spi_data);
        Io::write32(SPI3_BASE + offsetof(SPI_TypeDef, CR1),
                    SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_CPOL | SPI_CR1_CPHA |
                    SPI_CR1_BIDIMODE | SPI_CR1_BIDIOE | SPI_CR1_BR_1 | SPI_CR1_SPE);
        alternate<Io>(Pins::lcd_clock, 6);
        alternate<Io>(Pins::lcd_data, 6);
        Io::delay_us(Pins::lcd_reset_us);
        drive<Io>(Pins::lcd_reset, true);
        Io::delay_us(Pins::lcd_start_us);
        if (!command(0xAE)) {
            return error_ = Error::timeout;
        }
        for (const auto byte : Pins::lcd_commands) {
            if (!command(byte)) {
                return error_ = Error::timeout;
            }
            if constexpr (!monochrome) {
                if (byte == 0x2F) {
                    Io::delay_us(20'000);
                }
            }
        }
        set_backlight(true);
        return error_ = Error::none;
    }

    [[nodiscard]] static constexpr ui::Framebuffer& framebuffer() noexcept { return frame_; }
    [[nodiscard]] static bool busy() noexcept { return pending_ != 0 || settling_; }

    static void begin_frame() noexcept {
        if (busy() || error_ != Error::none) {
            return;
        }
        if (first_frame_) {
            pending_ = monochrome ? 0xFFU : 0xFFFFFFFFU;
            return;
        }
        const auto& pixels = frame_.bytes();
        for (unsigned band = 0; band < 8U; ++band) {
            const auto offset = band * width;
            const auto* const current = pixels.data() + offset;
            const auto* const previous = shadow_.data() + offset;
            if (std::memcmp(current, previous, width) == 0) {
                continue;
            }
            if constexpr (monochrome) {
                pending_ |= std::uint32_t{1} << band;
            } else {
                unsigned changed{};
                for (std::size_t x = 0; x < width; ++x) {
                    changed |= static_cast<unsigned>(current[x] ^ previous[x]);
                }
                for (unsigned pair = 0; pair < 4; ++pair) {
                    if ((changed & (3U << (pair * 2U))) != 0) {
                        pending_ |= std::uint32_t{1} << (band * 4U + pair);
                    }
                }
            }
        }
    }

    static Error service() noexcept {
        if (error_ != Error::none || !busy()) {
            return error_;
        }
        if (settling_) {
            settling_ = Io::now_us() - started_ < 20'000U;
            return Error::none;
        }
        const auto row = static_cast<unsigned>(std::countr_zero(pending_));
        if (!active_) {
            return start_row(row) ? Error::none : fail(Error::timeout);
        }
        const auto flags = Io::read32(dma_status);
        if ((flags & dma_errors) != 0) {
            return fail(Error::dma);
        }
        // DMA completion only means the last byte reached SPI's data register.
        if ((flags & DMA_HISR_TCIF7) == 0 || !spi_idle()) {
            return Io::now_us() - started_ < 10'000U ? Error::none : fail(Error::timeout);
        }
        Io::write32(spi_control2, 0);
        clear_dma_flags();
        drive<Io>(Pins::lcd_cs, true);
        active_ = false;
        remember_row(row);
        pending_ &= ~(std::uint32_t{1} << row);
        if (pending_ == 0 && first_frame_) {
            if (!command(0xAF)) {
                return fail(Error::timeout);
            }
            first_frame_ = false;
            started_ = Io::now_us();
            settling_ = true;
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
        if (stop_dma() && wait_for(spi_status, SPI_SR_TXE | SPI_SR_BSY, SPI_SR_TXE)) {
            drive<Io>(Pins::lcd_cs, true);
            (void)command(0xAE);
            Io::delay_us(3'000);
        } else {
            drive<Io>(Pins::lcd_cs, true);
        }
        pending_ = 0;
        active_ = settling_ = false;
        error_ = Error::not_initialized;
    }

  private:
    inline static constexpr bool monochrome = width == 128;
    inline static constexpr auto spi_control2 = SPI3_BASE + offsetof(SPI_TypeDef, CR2);
    inline static constexpr auto spi_status = SPI3_BASE + offsetof(SPI_TypeDef, SR);
    inline static constexpr auto spi_data = SPI3_BASE + offsetof(SPI_TypeDef, DR);
    inline static constexpr auto dma_control = DMA1_Stream7_BASE + offsetof(DMA_Stream_TypeDef, CR);
    inline static constexpr auto dma_status = DMA1_BASE + offsetof(DMA_TypeDef, HISR);
    inline static constexpr auto dma_errors = DMA_HISR_TEIF7 | DMA_HISR_DMEIF7 | DMA_HISR_FEIF7;

    inline static constinit ui::Framebuffer frame_{};
    inline static std::array<std::uint8_t, width * 8> shadow_{};
    inline static std::array<std::uint8_t, monochrome ? 0 : width> packed_{};
    inline static std::uint32_t pending_{}, started_{};
    inline static bool first_frame_{true}, active_{}, settling_{};
    inline static Error error_{Error::not_initialized};

    static void enable_clock(const std::size_t offset, const std::uint32_t bit) noexcept {
        const auto address = RCC_BASE + offset;
        Io::write32(address, Io::read32(address) | bit);
        (void)Io::read32(address);
    }

    static void clear_dma_flags() noexcept {
        Io::write32(DMA1_BASE + offsetof(DMA_TypeDef, HIFCR),
                    DMA_HIFCR_CTCIF7 | DMA_HIFCR_CHTIF7 | DMA_HIFCR_CTEIF7 |
                    DMA_HIFCR_CDMEIF7 | DMA_HIFCR_CFEIF7);
    }

    static bool stop_dma() noexcept {
        Io::write32(spi_control2, 0);
        Io::write32(dma_control, 0);
        if (!wait_for(dma_control, DMA_SxCR_EN, 0)) {
            return false;
        }
        clear_dma_flags();
        return true;
    }

    static Error fail(const Error error) noexcept {
        (void)stop_dma();
        (void)wait_for(spi_status, SPI_SR_TXE | SPI_SR_BSY, SPI_SR_TXE);
        drive<Io>(Pins::lcd_cs, true);
        pending_ = 0;
        active_ = false;
        return error_ = error;
    }

    static const std::uint8_t* row_data(const unsigned row) noexcept {
        return frame_.bytes().data() + (monochrome ? row : row / 4U) * width;
    }

    static bool start_row(const unsigned row) noexcept {
        const auto* data = row_data(row);
        if constexpr (monochrome) {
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
            for (std::size_t x = 0; x < width; ++x) {
                const auto pair = static_cast<unsigned>(data[x]) >> (row % 4U * 2U);
                packed_[x] = static_cast<std::uint8_t>(((pair & 1U) != 0 ? 0x0FU : 0U) |
                                                      ((pair & 2U) != 0 ? 0xF0U : 0U));
            }
            data = packed_.data();
        }
        drive<Io>(Pins::lcd_a0, true);
        drive<Io>(Pins::lcd_cs, false);
        Io::write32(DMA1_Stream7_BASE + offsetof(DMA_Stream_TypeDef, NDTR), width);
        Io::write32(DMA1_Stream7_BASE + offsetof(DMA_Stream_TypeDef, M0AR),
                    reinterpret_cast<std::uintptr_t>(data));
        Io::dma_barrier();
        started_ = Io::now_us();
        active_ = true;
        // SPI3_TX uses channel 0; leave its priority below the RF DMA streams.
        Io::write32(dma_control, DMA_SxCR_DIR_0 | DMA_SxCR_MINC | DMA_SxCR_EN);
        Io::write32(spi_control2, SPI_CR2_TXDMAEN);
        return true;
    }

    static void remember_row(const unsigned row) noexcept {
        // Callers keep the framebuffer stable while busy().
        auto* const previous = shadow_.data() + (monochrome ? row : row / 4U) * width;
        const auto* const data = row_data(row);
        if constexpr (monochrome) {
            std::memcpy(previous, data, width);
        } else {
            const auto mask = 3U << (row % 4U * 2U);
            for (std::size_t x = 0; x < width; ++x) {
                previous[x] = static_cast<std::uint8_t>((previous[x] & ~mask) | (data[x] & mask));
            }
        }
    }

    static bool spi_idle() noexcept {
        return (Io::read32(spi_status) & (SPI_SR_TXE | SPI_SR_BSY)) == SPI_SR_TXE;
    }

    static bool wait_for(const std::uintptr_t address, const std::uint32_t mask,
                         const std::uint32_t expected) noexcept {
        for (unsigned attempt = 0; attempt < 20'000; ++attempt) {
            if ((Io::read32(address) & mask) == expected) {
                return true;
            }
        }
        return false;
    }

    static bool command(const std::uint8_t byte) noexcept {
        drive<Io>(Pins::lcd_a0, false);
        drive<Io>(Pins::lcd_cs, false);
        const auto ready = wait_for(spi_status, SPI_SR_TXE, SPI_SR_TXE);
        if (ready) {
            Io::write8(spi_data, byte);
        }
        const auto sent = wait_for(spi_status, SPI_SR_TXE | SPI_SR_BSY, SPI_SR_TXE);
        drive<Io>(Pins::lcd_cs, true);
        return ready && sent;
    }
};

} // namespace coretx::stm32
