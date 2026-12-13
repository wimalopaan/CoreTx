// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/i6/hardware.hpp"
#include "coretx/radio/a7105.hpp"

namespace coretx::i6 {

template <typename Io> struct A7105 {
    using enum firmware::A7105FrontEnd;
    using Error = firmware::A7105Error;
    using State = firmware::A7105State;
    static constexpr std::array<std::uint8_t, 2> gio_functions{0x01, 0x3C}; // WTR on GIO1.

    static void initialize(const TimestampUs now) noexcept {
        using namespace firmware::a7105;
        power_off();
        Io::write32(kl16::registers::scgc4, Io::read32(kl16::registers::scgc4) | SIM_SCGC4_SPI0_MASK);
        Io::write8(spi_control, 0);
        Io::write8(spi_config, spi_bidirectional);
        Io::write8(spi_baud, SPI_BR_SPR(1)); // Mode 0 at 24 MHz bus clock / 4.
        Io::write32(kl16::pcr(sck), PORT_PCR_MUX(2));
        Io::write32(kl16::pcr(data), PORT_PCR_MUX(2));
        Io::write8(spi_control, SPI_C1_SPE_MASK | SPI_C1_MSTR_MASK);
        constexpr auto falling_edge = 0xAU;
        Io::write32(kl16::pcr(gio1), PORT_PCR_IRQC(falling_edge) | PORT_PCR_MUX(1));
        info_ = {State::starting, Error::none};
        const std::uint8_t reset_value = reset;
        if (!exchange(mode, {&reset_value, 1}, 0))
            return;
        started_ = now;
    }

    [[gnu::noinline]] static void service(const TimestampUs now) noexcept {
        using namespace firmware::a7105;
        if (info_.state != State::starting || (now - started_) < settling_time) {
            return;
        }
        if (!read_register(pll_ii))
            return;
        info_.signature = value();
        if (info_.signature != signature) {
            fail(Error::signature);
            return;
        }
        if (!read_register(pll_i))
            return;
        const auto original = value();
        const auto probe = static_cast<std::uint8_t>(original ^ probe_mask);
        if (!exchange(pll_i, {&probe, 1}, 0) || !read_register(pll_i))
            return;
        const auto tested = value();
        if (!exchange(pll_i, {&original, 1}, 0) || !read_register(pll_i))
            return;
        if (tested != probe || value() != original) {
            fail(Error::verify);
            return;
        }
        if (exchange(standby, {}, 0))
            info_.state = State::ready;
    }

    static void power_off() noexcept {
        front_end(off);
        kl16::drive<Io>(rf_select, true);
        info_.state = State::off;
        count_ = 0;
    }
    static void front_end(const firmware::A7105FrontEnd state) noexcept {
        Io::write32(kl16::gpio(Port::e) + 4U, kl16::mask(rf_disable[0]) | kl16::mask(rf_disable[1]));
        if (state != off) {
            kl16::drive<Io>(rf_disable[state == transmit ? 0 : 1], false);
        }
        info_.front_end = state;
    }
    static bool command(const std::uint8_t command, const std::span<const std::uint8_t> bytes,
                        const std::uint8_t count, TimestampUs) noexcept {
        if (info_.state != State::ready || bytes.size() > afhds2a::tx_size ||
            count > incoming_.size() || (count != 0 && !bytes.empty())) {
            fail(Error::sequence);
            return false;
        }
        count_ = count;
        if (command == firmware::a7105::transmit) {
            // Clear any old edge and latch the next falling edge without enabling the NVIC IRQ.
            Io::write32(gio1_flags, kl16::mask(gio1));
        }
        return exchange(command, bytes, count);
    }
    static constexpr bool busy() noexcept { return false; }
    [[gnu::always_inline]] static TimestampUs now_us() noexcept { return TimestampUs{Io::now_us()}; }
    static bool packet_completed_edge() noexcept {
        return (Io::read32(gio1_flags) & kl16::mask(gio1)) != 0;
    }
    static bool completed() noexcept { return info_.state == State::ready; }
    static firmware::A7105Info info() noexcept { return info_; }
    static std::uint8_t value() noexcept { return incoming_[0]; }
    static std::span<const std::uint8_t> payload() noexcept { return payload_storage(); }

  private:
    static constexpr Pin sck{Port::c, 5};
    static constexpr Pin data{Port::c, 6};
    static constexpr Pin gio1{Port::d, 3};
    static constexpr auto gio1_flags = kl16::port_control(gio1.port) + offsetof(PORT_Type, ISFR);
    static constexpr auto spi_status = SPI0_BASE + offsetof(SPI_Type, S);
    static constexpr auto spi_baud = SPI0_BASE + offsetof(SPI_Type, BR);
    static constexpr auto spi_config = SPI0_BASE + offsetof(SPI_Type, C2);
    static constexpr auto spi_control = SPI0_BASE + offsetof(SPI_Type, C1);
    static constexpr auto spi_data = SPI0_BASE + offsetof(SPI_Type, DL);
    static constexpr std::uint8_t spi_bidirectional = SPI_C2_SPC0_MASK, spi_drive = SPI_C2_BIDIROE_MASK;

    static bool exchange(const std::uint8_t command, const std::span<const std::uint8_t> bytes,
                         const unsigned read_count) noexcept {
        Io::write8(spi_config, spi_bidirectional | spi_drive);
        kl16::drive<Io>(rf_select, false);
        const auto write_count = 1U + bytes.size();
        for (std::size_t i{}; i < write_count; ++i) {
            if (!wait_spi(SPI_S_SPTEF_MASK))
                return spi_failure();
            Io::write8(spi_data, i == 0 ? command : bytes[i - 1]);
        }
        if (!wait_spi(SPI_S_SPTEF_MASK))
            return spi_failure();
        // SPTEF means the last byte reached the shifter, not that it has finished.
        Io::delay_us(2);
        (void)Io::read8(spi_status);
        (void)Io::read8(spi_data);
        Io::write8(spi_config, spi_bidirectional);
        for (unsigned i{}; i < read_count; ++i) {
            Io::write8(spi_data, 0);
            if (!wait_spi(SPI_S_SPRF_MASK))
                return spi_failure();
            incoming_[i] = Io::read8(spi_data);
        }
        kl16::drive<Io>(rf_select, true);
        return true;
    }
    static bool wait_spi(const std::uint8_t mask) noexcept {
        for (unsigned attempt{128}; attempt != 0; --attempt) {
            if ((Io::read8(spi_status) & (mask | SPI_S_MODF_MASK)) == mask)
                return true;
        }
        return false;
    }
    static bool spi_failure() noexcept {
        fail(Error::spi);
        Io::write8(spi_control, 0);
        return false;
    }
    static bool read_register(const std::uint8_t address) noexcept {
        return exchange(firmware::a7105::read | address, {}, 1);
    }
    static void fail(const Error error) noexcept {
        power_off();
        info_.state = State::failed;
        info_.error = error;
    }
    static std::span<std::uint8_t> payload_storage() noexcept {
        return {incoming_.data(), count_};
    }
    inline static std::array<std::uint8_t, afhds2a::rx_size> incoming_{};
    inline static firmware::A7105Info info_{State::off, Error::none};
    inline static TimestampUs started_{};
    inline static std::uint8_t count_{};
};

} // namespace coretx::i6
