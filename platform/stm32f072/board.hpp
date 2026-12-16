// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f072/extended_inputs.hpp"
#include "platform/stm32f072/hardware.hpp"
#include "platform/stm32f072/rf_modules.hpp"
#include "boards/i6s/power.hpp"
#include "boards/i6s/setup_controls.hpp"
#include "boards/i6s/touch_input.hpp"
#include "boards/i6x/keys.hpp"
#include "coretx/ui/translation.hpp"
#include "platform/stack_usage.hpp"
#include "platform/stm32f072/adc.hpp"
#include "platform/stm32f072/bluetooth.hpp"
#include "platform/stm32f072/bootloader.hpp"
#include "platform/stm32f072/buzzer.hpp"
#include "platform/stm32f072/eeprom.hpp"
#include "platform/stm32f072/lcd.hpp"
#include "platform/stm32f072/watchdog.hpp"

#include <string_view>
#include <type_traits>

extern "C" {
extern std::uint32_t __stack_limit;
}

namespace coretx::firmware::stm32f072 {

template <typename Io, typename Assignment, bool Touch = requires { Assignment::touch; }>
struct BoardInput {
    using Type = PhysicalInput<i6x::Keys<Io, Assignment>>;
};
template <typename Io, typename Assignment> struct BoardInput<Io, Assignment, true> {
    using Type = TouchInput<i6s::Touch<Io, Assignment>, i6s::SetupControls<Io, Assignment>>;
};

template <typename Io, typename Assignment = stm32f072::Hardware> struct Board {
    Board() = delete;
    using Hardware = Assignment;
    static_assert(Hardware::buzzer_timer != Hardware::clock_timer,
                  "Buzzer must not reconfigure the system clock");
    inline static constexpr std::string_view name = Hardware::name;
    inline static constexpr bool sb_three_position = Hardware::sb_three_position;
    using Adc = firmware::Adc<Io, Hardware, Hardware::adc_inputs, coherent_adc_snapshots>;
    using Input = typename BoardInput<Io, Hardware>::Type;
    using Inputs = ExtendedInputs<Io, Hardware>;
    using Display = Lcd<Io, Hardware>;
    using Probe = StorageProbe<Io, Hardware>;
    using Memory = Eeprom<Io, Hardware>;
    using Watchdog = firmware::Watchdog<Io>;
    using Bluetooth = std::conditional_t<features::bluetooth, BluetoothUart<Io, Hardware>, void>;
    // The i6S switches itself off with a held power button; the i6X has a mechanical switch.
    using Power = std::conditional_t<Hardware::power_latch, i6s::PowerButton, void>;
    inline static constexpr std::uint32_t startup_tone_hz = 2'200U;
    inline static constexpr DurationUs startup_tone_duration{150'000};
    using Bootloader = stm32f072::Bootloader<Io>;
    using Modules = RfModules<Io, Hardware>;
    using ExternalRFModule = typename Modules::ExternalRFModule;
    using RadioTimer = typename Modules::RadioTimer;
    using InternalRFModule = typename Modules::InternalRFModule;
    using Radio = typename Modules::Radio;

    static void prepare_power() noexcept {
        // The i6X has a mechanical switch; only the i6S needs the PB15 latch.
        if constexpr (Hardware::power_latch) {
            i6s::hold_power<Io, Hardware>(!Bootloader::cold_start());
        }
    }
    [[nodiscard]] static bool power_on_startup() noexcept {
        if constexpr (Hardware::power_latch) {
            if (Bootloader::cold_start()) {
                i6s::initialize_power_button<Io, Hardware>();
                if ((Clock<Io, Hardware::clock_timer>::initialize_timer(8'000'000U) !=
                     stm32f072::HardwareError::none) ||
                    (Display::initialize() != LcdError::none)) {
                    return false;
                }
                auto& display = Display::framebuffer();
                display.reset_clip();
                display.compact(false);
                display.clear();
                display.text(46, 8, "CoreTX");
                const std::string_view action{coretx::ui::tr::power_on_action};
                const std::string_view hold{coretx::ui::tr::power_on_hold};
                display.text((display.width - static_cast<int>(action.size()) * 6) / 2, 26, action);
                display.text((display.width - static_cast<int>(hold.size()) * 6) / 2, 36, hold);
                display.rectangle(12, 52, 104, 8);
                display.rectangle(13, 53, 102, 6, false);
                Display::begin_frame();
                using Sound = Buzzer<Io, Hardware::buzzer_timer, Hardware::buzzer>;
                Sound::initialize(8'000'000U);
                Sound::play(Io::now_us(), startup_tone_hz, startup_tone_duration);
                Bootloader::start_sampling();
                auto pressed = power_button_pressed();
                std::uint32_t held_ms{};
                constexpr auto hold_ms = Power::startup_hold_duration.count() / 1'000U;
                while (held_ms < hold_ms) {
                    if (!Bootloader::wait_tick()) {
                        Bootloader::stop_sampling();
                        return false;
                    }
                    const auto previous = pressed;
                    pressed = power_button_pressed();
                    held_ms = pressed && previous ? held_ms + 1U : 0U;
                    Sound::service(Io::now_us());
                    if (!Display::busy()) {
                        display.rectangle(14, 54, 100, 4, false);
                        display.rectangle(14, 54, static_cast<int>(held_ms * 100U / hold_ms), 4);
                        Display::begin_frame();
                    }
                    if (Display::service() != LcdError::none) {
                        Bootloader::stop_sampling();
                        return false;
                    }
                }
                Bootloader::stop_sampling();
                i6s::hold_power<Io, Hardware>();
                if (!finish_display_frame()) {
                    return false;
                }
                display.rectangle(14, 54, 100, 4);
                Display::begin_frame();
                if (!finish_display_frame()) {
                    return false;
                }
            }
        }
        return true;
    }
    [[nodiscard]] static stm32f072::BootloaderRequest bootloader_request() noexcept {
        using Request = stm32f072::BootloaderRequest;
        if (!Bootloader::cold_start()) {
            return Request::none;
        }
        using Buttons = std::conditional_t<Hardware::power_latch, i6s::SetupControls<Io, Hardware>,
                                           i6x::detail::KeysState<Io, Hardware>>;
        Buttons buttons{};
        if constexpr (Hardware::power_latch) {
            buttons.initialize();
        } else {
            buttons.initialize(TimestampUs{});
        }
        Bootloader::start_sampling();
        bool sampled = true;
        for (std::uint32_t ms{1}; ms <= 30; ++ms) {
            if (!Bootloader::wait_tick()) {
                sampled = false;
                break;
            }
            const auto now = TimestampUs{ms * 1'000U};
            if constexpr (Hardware::power_latch) {
                (void)buttons.service(now, false, 0, 0, false);
            } else {
                (void)buttons.service(now);
            }
        }
        Bootloader::stop_sampling();
        if constexpr (!Hardware::power_latch) {
            for (const auto pin : Hardware::key_columns) {
                drive<Io>(pin, true);
            }
        }
        if (!sampled) {
            return Request::error;
        }
        if constexpr (Hardware::power_latch) {
            return (buttons.buttons() & buttons.sample_buttons()) == 3 ? Request::requested
                                                                       : Request::none;
        } else {
            return (buttons.trim_buttons() & Hardware::bootloader_trim_mask) ==
                           Hardware::bootloader_trim_mask
                       ? Request::requested
                       : Request::none;
        }
    }
    [[nodiscard]] static bool bootloader_message() noexcept {
        // The LCD needs a microsecond clock, but ROM DFU must not depend on the HSE/PLL.
        if ((Clock<Io, Hardware::clock_timer>::initialize_timer(8'000'000U) !=
             stm32f072::HardwareError::none) ||
            (Display::initialize() != LcdError::none)) {
            return false;
        }
        auto& display = Display::framebuffer();
        display.reset_clip();
        display.compact(false);
        display.clear();
        display.text(22, 28, "DFU-Bootloader");
        Display::begin_frame();
        return finish_display_frame();
    }
    [[nodiscard]] static bool finish_display_frame() noexcept {
        const auto started = Io::now_us();
        for (std::uint32_t attempt{0}; attempt < stm32f072::ready_timeout; ++attempt) {
            if ((Display::service() != LcdError::none) || ((Io::now_us() - started) >= 250_ms)) {
                return false;
            }
            if (!Display::busy()) {
                return true;
            }
        }
        return false;
    }
    [[nodiscard]] static bool bootloader_startup(const bool software_dfu = false) noexcept {
        if (!power_on_startup()) {
            return false;
        }
        const auto software =
            software_dfu ? Bootloader::take_software_dfu() : stm32f072::BootloaderRequest::none;
        const auto request =
            software == stm32f072::BootloaderRequest::none ? bootloader_request() : software;
        if (request == stm32f072::BootloaderRequest::error) {
            return false;
        }
        if (request == stm32f072::BootloaderRequest::requested) {
            if (!bootloader_message()) {
                return false;
            }
            __disable_irq();
            if (!Bootloader::prepare()) {
                return false;
            }
            coretx_enter_rom_bootloader(Bootloader::address);
        }
        return true;
    }
    [[nodiscard]] static afhds2a::TxId transmitter_id() noexcept {
        return firmware::transmitter_id<Io>();
    }
    [[nodiscard]] static constexpr std::int32_t battery_millivolts(const std::uint16_t raw) noexcept {
        return stm32f072::battery_millivolts(raw);
    }
    static void power_off() noexcept {
        if constexpr (!std::is_void_v<RadioTimer>) {
            RadioTimer::stop();
        }
        internal_front_end_off<Io, Hardware::radio>();
        if constexpr (!std::is_void_v<ExternalRFModule>) {
            ExternalRFModule::power_off();
        } else {
            external_module_off<Io, Hardware>();
        }
        if constexpr (!std::is_void_v<Radio>) {
            Radio::power_off();
        }
    }
    [[nodiscard]] static BoardInitResult initialize() noexcept {
        if (Clock<Io, Hardware::clock_timer>::initialize() != HardwareError::none) {
            return BoardInitResult::failed;
        }
        if constexpr (Hardware::power_latch) {
            i6s::initialize_power_button<Io, Hardware>();
        }
        return BoardInitResult::ok;
    }
    [[nodiscard]] static bool power_button_pressed() noexcept
        requires(Hardware::power_latch)
    {
        return i6s::power_button_pressed<Io, Hardware>();
    }
    static void release_power() noexcept
        requires(Hardware::power_latch)
    {
        i6s::release_power<Io, Hardware>();
    }
    [[nodiscard]] static TimestampUs now_us() noexcept { return Io::now_us(); }
    [[nodiscard]] static bool stack_intact() noexcept {
        const volatile std::uint32_t* const guard = &__stack_limit;
        return inspect_stack(guard, 4).guard_intact;
    }
};

} // namespace coretx::firmware::stm32f072
