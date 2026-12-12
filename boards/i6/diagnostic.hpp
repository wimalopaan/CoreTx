// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/i6/hardware.hpp"
#include "coretx/core/controls.hpp"
#include "coretx/ui/ui.hpp"
#include "coretx/version.hpp"

namespace coretx::i6 {

class Diagnostic {
  public:
    constexpr Diagnostic() noexcept {
        setup_.calibration.fill({0, 2048, 4095});
        model_.inputs.resize<6>();
        model_.mixes.resize<6>();
        for (std::uint8_t i = 0; i < 6; ++i) {
            model_.inputs[i].destination = i;
            model_.inputs[i].source.index = i;
            model_.mixes[i].destination = i;
            model_.mixes[i].source.index = i;
        }
    }

    [[nodiscard]] constexpr bool update(const Snapshot &snapshot) noexcept {
        RawControls raw{};
        for (std::size_t i = 0; i < 6; ++i)
            raw.analogs[i] = snapshot.adc[i];
        const auto prepared = prepare_controls(setup_, raw);
        if (!prepared)
            return false;
        auto controls = prepared.controls;
        controls.active_analogs = 0x3F;
        controls.active_switches = 0xF;
        controls.switches[0] = binary_switch(snapshot.switch_levels & 1U);
        controls.switches[1] = binary_switch(snapshot.switch_levels & 2U);
        controls.switches[2] = snapshot.adc[7] < 1365   ? SwitchPosition::up
                               : snapshot.adc[7] < 2730 ? SwitchPosition::middle
                                                        : SwitchPosition::down;
        controls.switches[3] = binary_switch(snapshot.switch_levels & 4U);
        evaluation_ = evaluate(model_, controls);
        navigate(snapshot.pressed[2]);
        return static_cast<bool>(evaluation_);
    }

    constexpr void render(ui::Framebuffer &display, const Snapshot &snapshot) const noexcept {
        display.clear();
        display.compact();
        display.text(0, 0, "CoreTX i6 DIAG v");
        display.unsigned_number(73, 0, firmware_version);
        constexpr std::array<std::string_view, 4> names{"ADC", "KEYS", "CORE", "LCD"};
        display.text(80, 0, names[page_]);
        display.unsigned_number(127, 0, page_ + 1U);
        display.text(0, 9, "RF OFF / EEPROM UNTOUCHED");
        if (page_ == 0) {
            constexpr std::array<std::string_view, 8> labels{"D6/7B", "D5/6B",  "D1/5B",  "C2/11",
                                                             "VrA/3", "VrB/7A", "BAT/4B", "SC/14"};
            for (std::size_t i = 0; i < snapshot.adc.size(); ++i) {
                const int x = static_cast<int>(i % 2) * 64;
                const int y = 20 + static_cast<int>(i / 2) * 8;
                display.text(x, y, labels[i]);
                display.unsigned_number(x + 62, y, snapshot.adc[i]);
            }
            display.text(0, 52, "RAW / AXES NOT CALIBRATED");
        } else if (page_ == 1) {
            display.text(0, 20, "DN UP OK BACK BIND");
            constexpr std::array<int, 4> columns{0, 12, 24, 36};
            for (std::size_t i = 0; i < columns.size(); ++i)
                display.text(columns[i], 28, (snapshot.pressed[2] & (1U << i)) ? "ON" : "--");
            display.text(56, 28, snapshot.bind_pressed ? "ON" : "--");
            display.text(0, 36, "TRIM R1:");
            display.unsigned_number(46, 36, snapshot.pressed[0]);
            display.text(64, 36, "R2:");
            display.unsigned_number(94, 36, snapshot.pressed[1]);
            display.text(0, 44, "SA SB SD LEVELS:");
            display.unsigned_number(86, 44, snapshot.switch_levels);
            display.text(0, 52, "TRIMS=BITMASK / SWITCHES=RAW");
        } else if (page_ == 2) {
            for (std::size_t i = 0; i < 6; ++i) {
                const int x = static_cast<int>(i % 2) * 64;
                const int y = 20 + static_cast<int>(i / 2) * 9;
                display.text(x, y, "CH");
                display.unsigned_number(x + 11, y, static_cast<std::uint32_t>(i + 1));
                display.number(x + 62, y, evaluation_.frame.channels[i]);
            }
            display.text(0, 48, "UNCALIBRATED / NO RF OUTPUT");
        } else {
            constexpr int top = 20, bottom = 52, step = 8;
            constexpr int height = bottom - top + 1;
            for (int x = 0; x < display.width; x += step)
                display.rectangle(x, top, 1, height);
            for (int y = top; y <= bottom; y += step)
                display.rectangle(0, y, display.width, 1);
            display.rectangle(display.width - 1, top, 1, height);
        }
        display.text(0, 59, "UP/DN/OK PAGE  BACK=ADC");
    }

    [[nodiscard]] constexpr const Evaluation &evaluation() const noexcept { return evaluation_; }
    [[nodiscard]] constexpr std::uint8_t page() const noexcept { return page_; }

  private:
    [[nodiscard]] static constexpr SwitchPosition binary_switch(const unsigned high) noexcept {
        return high ? SwitchPosition::down : SwitchPosition::up;
    }

    constexpr void navigate(const std::uint8_t pressed) noexcept {
        if (pressed != candidate_) {
            candidate_ = pressed;
            return;
        }
        if (pressed == stable_)
            return;
        const auto newly_pressed = static_cast<std::uint8_t>(pressed & ~stable_);
        stable_ = pressed;
        if (newly_pressed == 1 || newly_pressed == 4)
            page_ = static_cast<std::uint8_t>((page_ + 1U) % 4U);
        else if (newly_pressed == 2)
            page_ = static_cast<std::uint8_t>((page_ + 3U) % 4U);
        else if (newly_pressed == 8)
            page_ = 0;
    }

    Model model_{};
    ControlSetup setup_{};
    Evaluation evaluation_{};
    std::uint8_t page_{};
    std::uint8_t candidate_{};
    std::uint8_t stable_{};
};

} // namespace coretx::i6
