// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/application.hpp"
#include "boards/common/button_navigation.hpp"
#include "boards/common/eeprom24xx.hpp"
#include "boards/i6/a7105.hpp"
#include "boards/i6/driver.hpp"
#include "platform/kl16/crsf.hpp"
#include "platform/kl16/i2c.hpp"

extern "C" std::uint32_t __stack_limit;

namespace coretx::i6 {
namespace fw = coretx::firmware;
using coretx::literals::operator""_us;

inline constexpr Pin elrs_enable{Port::d, 2};

[[nodiscard]] constexpr auto stock_samples(const Snapshot& snapshot) noexcept {
    const auto binary = [&](unsigned bit) -> std::uint16_t {
        return (snapshot.switch_levels & (1U << bit)) ? 4095 : 0;
    };
    const auto& adc = snapshot.adc;
    return std::array<std::uint16_t, fw::battery_index + 1>{
        adc[0], adc[1], adc[2], adc[3], binary(0), binary(1),
        adc[4], adc[5], adc[7], binary(2), adc[6]};
}

template <typename Io> struct Board {
    using Hardware = Driver<Io>;
    using Bus = kl16::GpioI2c<Io, Pin{Port::e, 24}, Pin{Port::e, 25}>;

    struct EepromBus : Bus {
        static void protect(const bool enabled) noexcept {
            write_blocked_ = !enabled && !write_armed_;
        }
        static fw::I2cError start() noexcept {
            return write_blocked_ ? fw::I2cError::invalid_request : Bus::start();
        }
        inline static bool write_armed_{};

      private:
        inline static bool write_blocked_{};
    };

    using Memory = fw::Eeprom24xx<EepromBus, 0x50, 16'384>;
    static_assert(fw::models::memory_size <= Memory::capacity);
    using Probe = fw::FixedEepromProbe<Memory>;
    using Radio = std::conditional_t<fw::features::a7105, A7105<Io>, void>;
    using InternalRFModule = std::conditional_t<fw::features::a7105, fw::Afhds2a<Radio>, void>;
    using ExternalRFModule =
        std::conditional_t<fw::features::crsf, kl16::CrsfUart0<Io, elrs_enable>, void>;
    inline static constexpr auto name = "FlySky FS-i6";
    inline static constexpr bool sb_three_position = false;
    inline static constexpr std::uint32_t stack_marker = 0xC012A516;

    [[nodiscard]] static constexpr InputSetup input_defaults() noexcept {
        InputSetup defaults{};
        defaults.external_module = false;
        defaults.trim_beep = false;
        return defaults;
    }

    struct Adc {
        static fw::AdcError initialize() noexcept {
            Hardware::initialize_inputs();
            return error_ = Hardware::initialize_adc() ? fw::AdcError::none : fw::AdcError::sequence;
        }
        static fw::AdcError set_extended(const bool enabled) noexcept {
            return enabled ? fw::AdcError::sequence : fw::AdcError::none;
        }
        static fw::ScanEvent service(const TimestampUs now) noexcept {
            if (error_ == fw::AdcError::sequence)
                return fw::ScanEvent::failed;
            if (sampled_ && (now - last_sample_) < 5'000_us)
                return fw::ScanEvent::pending;
            last_sample_ = now;
            sampled_ = true;
            if (!Hardware::sample(snapshot_)) {
                error_ = fw::AdcError::timeout;
                snapshot_.pressed = {};
                snapshot_.switch_levels = 0;
                navigation_ = {};
                return fw::ScanEvent::failed;
            }
            samples_ = stock_samples(snapshot_);
            error_ = fw::AdcError::none;
            return fw::ScanEvent::complete;
        }
        static fw::AdcError error() noexcept { return error_; }
        static const auto& samples() noexcept { return samples_; }

      private:
        inline static decltype(stock_samples(Snapshot{})) samples_{};
        inline static TimestampUs last_sample_{};
        inline static fw::AdcError error_{};
        inline static bool sampled_{};
    };

    struct Keys {
        static void initialize() noexcept { navigation_ = {}; }
        static fw::Key service(const TimestampUs now) noexcept {
            if (Adc::error() != fw::AdcError::none)
                return fw::Key::none;
            const auto& rows = snapshot_.pressed;
            const auto buttons = static_cast<std::uint8_t>(
                ((rows[2] & 1U) << 3U) | ((rows[2] & 2U) << 1U) |
                ((rows[2] & 4U) >> 1U) | ((rows[2] & 8U) >> 3U));
            const auto trims = static_cast<std::uint8_t>(rows[0] | (rows[1] << 4U));
            return navigation_.service(now, buttons, trims);
        }
        static bool ok_held() noexcept { return navigation_.ok_held(); }
        static std::uint8_t trim_buttons() noexcept { return navigation_.trims(); }
        static bool active() noexcept { return snapshot_.pressed[2] != 0 || trim_buttons() != 0; }
    };

    struct Inputs {
        static void initialize() noexcept {}
        static void configure(std::uint8_t) noexcept {}
        static std::uint8_t read() noexcept { return 0; }
        static void service(TimestampUs, bool) noexcept {}
        static void play(TimestampUs, std::uint32_t, DurationUs) noexcept {}
        static void stop() noexcept {}
    };

    struct Display {
        static fw::LcdError initialize() noexcept {
            Hardware::lcd_initialize();
            return fw::LcdError::none;
        }
        static constexpr ui::PageFramebuffer& framebuffer() noexcept { return frame_; }
        static void set_backlight(const bool enabled) noexcept {
            kl16::drive<Io>(backlight, enabled);
        }
        static void begin_frame() noexcept { page_ = 0; }
        static bool busy() noexcept { return page_ < 8; }
        static void begin_page() noexcept { frame_.clip_page(page_); }
        static void send_page() noexcept {
            Hardware::lcd_page(frame_, page_);
            ++page_;
        }

      private:
        inline static constinit ui::PageFramebuffer frame_{};
        inline static std::uint8_t page_{};
    };

    struct Watchdog {
        static void mark(unsigned) noexcept {}
        static constexpr std::uint32_t resets() noexcept { return 0; }
        static constexpr std::uint32_t last_fault() noexcept { return 0; }
    };

    static fw::stm32f072::HardwareError initialize() noexcept {
        kl16::input<Io>(bind);
        // Explicit opt-in before any code can write CoreTX records to the stock EEPROM.
        EepromBus::write_armed_ = !kl16::level<Io>(bind);
        return fw::stm32f072::HardwareError::none;
    }
    static constexpr std::int32_t battery_millivolts(const std::uint16_t raw) noexcept {
        return static_cast<std::int32_t>((static_cast<std::uint32_t>(raw) * 6600U + 2047U) / 4095U);
    }
    static TimestampUs now_us() noexcept { return TimestampUs{Io::now_us()}; }
    static afhds2a::TxId transmitter_id() noexcept {
        const auto id = Io::read32(kl16::registers::uid_low);
        return {afhds2a::valid_id(id) ? id : 0xC012A516U};
    }
    static bool model_writes_armed() noexcept { return EepromBus::write_armed_; }
    static bool stack_intact() noexcept {
        return *static_cast<volatile std::uint32_t*>(&__stack_limit) == stack_marker;
    }
    static void power_off() noexcept {
        kl16::drive<Io>(elrs_enable, false);
    }

  private:
    inline static Snapshot snapshot_{};
    inline static fw::ButtonNavigation navigation_{};
};

} // namespace coretx::i6
