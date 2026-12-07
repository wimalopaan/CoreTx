// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/t12/hardware.hpp"
#include "coretx/core/controls.hpp"
#include "coretx/ui/ui.hpp"

namespace coretx::t12 {

class Diagnostic {
  public:
    constexpr Diagnostic() noexcept {
        setup_.calibration.fill({0, 2048, 4095});
        model_.inputs.resize<6>();
        model_.mixes.resize<6>();
        for (std::uint8_t i = 0; i < 6; ++i) {
            setup_.mapping[i].reversed = analogs[i].inverted;
            model_.inputs[i].destination = i;
            model_.inputs[i].source.index = i;
            model_.mixes[i].destination = i;
            model_.mixes[i].source.index = i;
        }
    }

    [[nodiscard]] constexpr bool update(const Snapshot &snapshot) noexcept {
        RawControls raw{};
        for (std::size_t i = 0; i < 6; ++i) {
            if (snapshot.adc[i] > 4095)
                return false;
            raw.analogs[i] = snapshot.adc[i];
        }
        for (std::size_t i = 0; i < three_position.size(); ++i) {
            const auto contacts = snapshot.switch_contacts[i];
            if (contacts > 2)
                return false;
            raw.switches[i] = contacts == 1   ? SwitchPosition::down
                              : contacts == 2 ? SwitchPosition::up
                                              : SwitchPosition::middle;
        }
        for (std::size_t i = 0; i < two_position.size(); ++i)
            raw.switches[i + 4] =
                (snapshot.binary_switches & (1U << i)) ? SwitchPosition::down : SwitchPosition::up;
        const auto prepared = prepare_controls(setup_, raw);
        if (!prepared)
            return false;
        auto controls = prepared.controls;
        controls.active_analogs = 0x3F;
        controls.active_switches = 0x3F;
        evaluation_ = evaluate(model_, controls);
        if (!evaluation_)
            return false;
        if (snapshot.keys != candidate_) {
            candidate_ = snapshot.keys;
        } else if (snapshot.keys != stable_) {
            const auto pressed = static_cast<std::uint8_t>(snapshot.keys & ~stable_);
            stable_ = snapshot.keys;
            if (pressed == 1)
                page_ = 0;
            else if (pressed == 2 || pressed == 8 || pressed == 32)
                page_ = static_cast<std::uint8_t>((page_ + 1U) % 4U);
            else if (pressed == 4 || pressed == 16)
                page_ = static_cast<std::uint8_t>((page_ + 3U) % 4U);
        }
        return true;
    }

    constexpr void render(ui::Framebuffer &display, const Snapshot &snapshot) const noexcept {
        display.clear();
        display.compact();
        display.text(0, 0, "CoreTX T12 DIAGNOSTIC");
        display.text(0, 9, "RF OFF / STORAGE UNTOUCHED");
        if (page_ == 0) {
            constexpr std::array<std::string_view, 7> labels{"LH", "LV", "RV",     "RH",
                                                             "S1", "S2", "BAT raw"};
            for (std::size_t i = 0; i < snapshot.adc.size(); ++i) {
                const int x = static_cast<int>(i % 2) * 64;
                const int y = 20 + static_cast<int>(i / 2) * 8;
                display.text(x, y, labels[i]);
                display.unsigned_number(x + 62, y, snapshot.adc[i]);
            }
        } else if (page_ == 1) {
            display.text(0, 20, "KEYS / TRIMS bitmask");
            display.unsigned_number(42, 29, snapshot.keys);
            display.unsigned_number(106, 29, snapshot.trims);
            display.text(0, 38, "SA SB SC SD / SG SH");
            for (std::size_t i = 0; i < 4; ++i)
                display.unsigned_number(8 + static_cast<int>(i) * 16, 47,
                                        snapshot.switch_contacts[i]);
            display.unsigned_number(106, 47, snapshot.binary_switches);
        } else if (page_ == 2) {
            for (std::size_t i = 0; i < 6; ++i) {
                const int x = static_cast<int>(i % 2) * 64;
                const int y = 20 + static_cast<int>(i / 2) * 9;
                display.text(x, y, "CH");
                display.unsigned_number(x + 11, y, static_cast<std::uint32_t>(i + 1));
                display.number(x + 62, y, evaluation_.frame.channels[i]);
            }
            display.text(0, 49, "UNCALIBRATED / NO RF");
        } else {
            for (int x = 0; x < 128; x += 8)
                display.rectangle(x, 20, 1, 34);
            for (int y = 20; y < 54; y += 8)
                display.rectangle(0, y, 128, 1);
            display.rectangle(127, 20, 1, 34);
            display.rectangle(0, 53, 128, 1);
        }
        display.text(0, 59, "ARROWS/ENT PAGE EXIT=ADC");
    }

    [[nodiscard]] constexpr const Evaluation &evaluation() const noexcept { return evaluation_; }
    [[nodiscard]] constexpr std::uint8_t page() const noexcept { return page_; }

  private:
    Model model_{};
    ControlSetup setup_{};
    Evaluation evaluation_{};
    std::uint8_t page_{};
    std::uint8_t candidate_{};
    std::uint8_t stable_{};
};

} // namespace coretx::t12
