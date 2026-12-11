// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/controls.hpp"
#include "boards/common/multiswitch_ui.hpp"
#include "coretx/ui/input.hpp"
#include "coretx/ui/translation.hpp"

namespace coretx::firmware {

class CompactMultiSwitchMenu {
  public:
    [[nodiscard]] constexpr bool editing() const noexcept { return editing_; }

    template <typename Store>
    constexpr bool handle(const Key key, Store& store, Diagnostics& diagnostics) noexcept {
        namespace tr = coretx::ui::tr;
        if (key == Key::none) {
            return true;
        }
        notice_ = nullptr;
        if (key == Key::cancel_long) {
            return false;
        }
        if (key == Key::cancel) {
            if (editing_) {
                editing_ = false;
            } else if (level_ != Level::pages) {
                level_ = level_ == Level::button ? Level::page : Level::pages;
            } else {
                return false;
            }
            return true;
        }
        if (store.busy() || !store.editable()) {
            notice_ = store.message();
            return true;
        }
        auto& page = store.data().model.multiswitch[page_];
        if (key == Key::up || key == Key::down) {
            const auto delta = key == Key::up ? -1 : 1;
            if (editing_) {
                const auto f = field();
                const auto minimum = f == Field::address ? -1 : 0;
                const auto maximum = f == Field::address ? 255 : f == Field::output ? 7 : 1;
                draft_ = static_cast<std::int16_t>(std::clamp(draft_ - delta, minimum, maximum));
            } else {
                auto& row = level_ == Level::pages ? page_ : level_ == Level::page ? row_ : button_row_;
                const auto maximum = level_ == Level::pages ? multiswitch_page_count - 1
                                     : level_ == Level::page ? multiswitch_buttons(page.layout)
                                                             : 2;
                row = static_cast<std::uint8_t>(std::clamp(row + delta, 0, static_cast<int>(maximum)));
            }
        } else if (key == Key::ok) {
            if (level_ == Level::pages) {
                level_ = Level::page;
                row_ = 0;
            } else if (level_ == Level::page && row_ != 0) {
                level_ = Level::button;
                button_row_ = 0;
            } else if (!editing_) {
                draft_ = value(page);
                editing_ = true;
            } else {
                const auto old = page;
                if (level_ == Level::page) {
                    page.address = draft_;
                } else if (field() == Field::output) {
                    (void)page.controls[button()].set_output(static_cast<std::uint8_t>(draft_));
                } else if (field() == Field::address) {
                    (void)page.controls[button()].set_address(draft_);
                } else {
                    const auto bit = 1U << button();
                    page.momentary = static_cast<std::uint8_t>((page.momentary & ~bit) |
                                                               (draft_ ? bit : 0U));
                }
                if (const auto status = coretx::validate(diagnostics.model()); !status) {
                    page = old;
                    notice_ = status.code == ErrorCode::multiswitch_duplicate
                                  ? tr::multiswitch_duplicate : tr::multiswitch_invalid;
                } else if (!store.save()) {
                    page = old;
                    notice_ = store.message();
                } else {
                    editing_ = false;
                    diagnostics.constrain_page();
                    diagnostics.refresh_model();
                }
            }
        }
        return true;
    }

    constexpr void render(const Model& model, coretx::ui::Framebuffer& display) const noexcept {
        namespace tr = coretx::ui::tr;
        const auto& page = model.multiswitch[page_];
        display.clear();
        display.compact(false);
        display.text(0, 0, tr::menu_multiswitch);
        display.number(126, 0, page_ + 1);
        if (level_ == Level::page && row_ != 0) {
            MultiSwitchLabel fallback{};
            display.text(4, 25, multiswitch_label(page.labels[button()], fallback, button()));
            display.number(124, 25, static_cast<int>(button()) + 1);
        } else {
            constexpr std::array labels{tr::multiswitch_address, tr::multiswitch_output,
                                        tr::multiswitch_type};
            const auto f = field();
            const auto selected = editing_ ? draft_ : value(page);
            display.text(0, 18, labels[static_cast<std::size_t>(f)]);
            if (level_ == Level::button) {
                display.number(124, 18, static_cast<int>(button()) + 1);
            }
            if (f == Field::address) {
                if (selected < 0) {
                    display.text(4, 32, level_ == Level::button ? "-" : tr::radio_off);
                } else {
                    display.number(124, 32, selected);
                }
            } else if (f == Field::output) {
                display.number(124, 32, selected + 1);
            } else {
                display.text(4, 32, selected ? tr::multiswitch_momentary : tr::multiswitch_toggle);
            }
        }
        display.small_text(0, 58, notice_ ? notice_ : editing_ ? tr::crsf_confirm : tr::menu_help);
    }

  private:
    enum class Level : std::uint8_t { pages, page, button };
    enum class Field : std::uint8_t { address, output, type };

    [[nodiscard]] constexpr std::size_t button() const noexcept { return row_ - 1U; }
    [[nodiscard]] constexpr Field field() const noexcept {
        if (level_ != Level::button) {
            return Field::address;
        }
        return button_row_ == 0 ? Field::output : button_row_ == 1 ? Field::type : Field::address;
    }
    [[nodiscard]] constexpr std::int16_t value(const MultiSwitchPage& page) const noexcept {
        switch (field()) {
        case Field::address:
            return level_ != Level::button ? page.address : page.controls[button()].address();
        case Field::output:
            return page.controls[button()].output();
        case Field::type:
            return (page.momentary >> button()) & 1;
        }
        return 0;
    }
    const char* notice_{};
    std::int16_t draft_{};
    std::uint8_t page_{}, row_{}, button_row_{};
    Level level_{};
    bool editing_{};
};

} // namespace coretx::firmware
