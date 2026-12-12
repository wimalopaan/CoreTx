// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/button_navigation.hpp"
#include "boards/i6x/hardware.hpp"
#include "platform/stm32f072/gpio.hpp"

namespace coretx::firmware::i6x {

using coretx::firmware::Key;

namespace detail {

template <typename Io, typename Assignment = Hardware> class KeysState {
    static constexpr auto first_column = Assignment::key_columns[0];
    inline static constexpr std::uint16_t trim_mask = 0xFFU;
    inline static constexpr std::uint16_t navigation_mask = 0xF00U;
    static_assert(
        [] {
            for (std::size_t i{0}; i < Assignment::key_columns.size(); ++i) {
                if ((Assignment::key_columns[i].port != first_column.port) ||
                    (Assignment::key_columns[i].index != (first_column.index + i))) {
                    return false;
                }
            }
            return Assignment::key_columns.size() == 3;
        }(),
        "Key columns must be three consecutive pins on one port");

  public:
    constexpr void initialize(const TimestampUs now = Io::now_us()) noexcept {
        *this = {};
        Io::write(stm32f072::Rcc::ahbenr, Io::read(stm32f072::Rcc::ahbenr) |
                                              gpio_clocks(Assignment::key_columns) |
                                              gpio_clock({Assignment::key_rows_port, 0}));
        (void)Io::read(stm32f072::Rcc::ahbenr);
        for (std::uint8_t i{first_column.index}; i < (first_column.index + 3U); ++i) {
            const Pin column{first_column.port, i};
            drive<Io>(column, true);
            configure<Io>(column, false);
            // Released columns must not short a selected column through multiple keys.
            Io::write(stm32f072::Gpio::otyper(column.port),
                      Io::read(stm32f072::Gpio::otyper(column.port)) |
                          (std::uint32_t{GPIO_OTYPER_OT_0} << column.index));
        }
        for (std::uint8_t i{0}; i < 4; ++i) {
            configure_input<Io>({Assignment::key_rows_port,
                                 static_cast<std::uint8_t>(Assignment::key_rows_first + i)});
        }
        drive<Io>({first_column.port, first_column.index}, false);
        changed_ = now;
        selected_at_ = changed_;
    }
    [[nodiscard]] constexpr Key service(const TimestampUs now) noexcept {
        if ((now - selected_at_) < 1'000_us) {
            return Key::none;
        }
        const auto rows = (~Io::read(stm32f072::Gpio::idr(Assignment::key_rows_port)) >>
                           Assignment::key_rows_first) &
                          0xFU;
        pending_ |= static_cast<std::uint16_t>(rows << (column_ * 4U));
        drive<Io>({first_column.port, static_cast<std::uint8_t>(first_column.index + column_)},
                  true);
        column_ = static_cast<std::uint8_t>((column_ + 1U) % 3U);
        drive<Io>({first_column.port, static_cast<std::uint8_t>(first_column.index + column_)},
                  false);
        selected_at_ = now;
        if (column_ != 0) {
            return Key::none;
        }
        bool ghosted{};
        const auto matrix = static_cast<unsigned>(pending_);
        for (unsigned a{0}; a < Assignment::key_columns.size(); ++a) {
            for (unsigned b{a + 1}; b < Assignment::key_columns.size(); ++b) {
                ghosted = ghosted ||
                          (std::popcount(((matrix >> (a * 4)) & (matrix >> (b * 4))) & 0xFU) >= 2);
            }
        }
        const auto navigation = static_cast<std::uint16_t>(pending_ & navigation_mask);
        const bool ambiguous = ghosted || (std::popcount(navigation) > 1);
        if (ambiguous) {
            suppress_release_ = true;
        }
        const auto sample = ghosted ? std::uint16_t{} : pending_;
        pending_ = 0;
        if (sample != candidate_) {
            candidate_ = sample;
            changed_ = now;
        }
        if ((now - changed_) < button_detail::debounce) {
            return Key::none;
        }
        if (!ambiguous && sample == 0 && held_trims_ == 0 && press_.held() == 0) {
            suppress_release_ = false;
        }
        const auto current = ambiguous ? std::uint8_t{} : navigation_bits(sample);
        const bool released = current == 0 && press_.held() != 0;
        const auto event = press_.service(now, current, !suppress_release_);
        held_trims_ = static_cast<std::uint8_t>(sample & trim_mask);
        if (!ambiguous && released) {
            suppress_release_ = false;
        }
        return event;
    }

    [[nodiscard]] constexpr bool ok_held() const noexcept {
        return press_.ok_held(navigation_bits(candidate_)) && !suppress_release_;
    }
    [[nodiscard]] constexpr std::uint8_t trim_buttons() const noexcept {
        return static_cast<std::uint8_t>(held_trims_ & candidate_ & trim_mask);
    }
    [[nodiscard]] constexpr bool active() const noexcept {
        return (press_.held() & navigation_bits(candidate_)) != 0 || trim_buttons() != 0;
    }

  private:
    static constexpr std::uint8_t navigation_bits(const std::uint16_t sample) noexcept {
        return static_cast<std::uint8_t>((sample & navigation_mask) >> 8);
    }
    button_detail::Press<ButtonOrder::down_first> press_{};
    TimestampUs selected_at_{};
    TimestampUs changed_{};
    std::uint16_t pending_{};
    std::uint16_t candidate_{};
    std::uint8_t held_trims_{};
    std::uint8_t column_{};
    bool suppress_release_{};
};

} // namespace detail

template <typename Io, typename Assignment = Hardware> class Keys {
  public:
    Keys() = delete;

    static void initialize() noexcept { state_.initialize(); }
    [[nodiscard]] static Key service(const TimestampUs now) noexcept { return state_.service(now); }
    [[nodiscard]] static bool ok_held() noexcept { return state_.ok_held(); }
    [[nodiscard]] static std::uint8_t trim_buttons() noexcept { return state_.trim_buttons(); }
    [[nodiscard]] static bool active() noexcept { return state_.active(); }

  private:
    inline static constinit detail::KeysState<Io, Assignment> state_{};
};

} // namespace coretx::firmware::i6x
