// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/radio/crsf_compact_config.hpp"
#include "coretx/ui/input.hpp"
#include "coretx/ui/translation.hpp"
#include "coretx/ui/ui.hpp"

namespace coretx::firmware {

namespace compact_crsf_menu_detail {
namespace cfg = crsf::config;
namespace tr = ui::tr;

#if defined(CORETX_KL16_FLASH_OPTIMIZATIONS) && CORETX_KL16_FLASH_OPTIMIZATIONS && CORETX_CRSF
[[gnu::used, gnu::section(".kl16_early_rodata")]]
#endif
inline constexpr std::array<const char*, 8> errors{
    nullptr, tr::crsf_timeout, tr::crsf_invalid, tr::crsf_limit, tr::crsf_unsupported,
    tr::crsf_verify, tr::crsf_link, tr::crsf_invalid};

[[nodiscard]] inline const char* error(cfg::Error value) noexcept {
    return errors[static_cast<std::size_t>(value)];
}

} // namespace compact_crsf_menu_detail

class CompactCrsfMenu {
  public:
    [[nodiscard]] bool visible() const noexcept { return visible_; }

    void open(crsf::config::CompactClient& client, TimestampUs now) noexcept {
        visible_ = true;
        edit_ = Edit::none;
        pending_ok_ = false;
        device_ = 0;
        client.open(now);
    }

    void close(crsf::config::CompactClient& client) noexcept {
        visible_ = false;
        edit_ = Edit::none;
        pending_ok_ = false;
        client.close();
    }

    void handle(Key key, crsf::config::CompactClient& client, TimestampUs now) noexcept {
        namespace cfg = crsf::config;
        if (!visible_ || (key == Key::none && !pending_ok_)) {
            return;
        }
        const bool back = key == Key::cancel || key == Key::cancel_long;
        if (back) {
            pending_ok_ = false;
        }
        if (client.command() != cfg::Command::idle) {
            if (back) {
                client.cancel_command();
            } else if (key == Key::ok) {
                client.confirm_command();
            }
            return;
        }
        if (edit_ != Edit::none) {
            if (back) {
                edit_ = Edit::none;
            } else if (edit_ == Edit::command) {
                if (key == Key::ok) {
                    edit_ = Edit::none;
                    client.start_command(now);
                }
            } else if (const auto entry = client.parameter()) {
                if (key == Key::ok) {
                    if (value_ == entry->value || client.write(value_)) {
                        edit_ = Edit::none;
                    }
                } else if (key == Key::up || key == Key::down) {
                    const auto next = value_ + (key == Key::up ? entry->step : -entry->step);
                    if (entry->type == crsf::CRSF_TEXT_SELECTION) {
                        value_ = next > entry->maximum   ? entry->minimum
                                 : next < entry->minimum ? entry->maximum
                                                         : next;
                    } else {
                        value_ = std::clamp(next, entry->minimum, entry->maximum);
                    }
                }
            }
            return;
        }
        if (key == Key::cancel_long || (back && client.mode() == cfg::Mode::devices)) {
            close(client);
        } else if (back) {
            client.back(now);
            device_ = 0;
        } else if (client.mode() == cfg::Mode::devices) {
            if (key == Key::up && device_ != 0) {
                --device_;
            } else if (key == Key::down && device_ + 1U < client.device_count()) {
                ++device_;
            } else if (key == Key::ok) {
                client.select(device_);
            }
        } else if (!client.busy()) {
            if (pending_ok_ || key == Key::ok) {
                if (!pending_ok_ && !client.focus()) {
                    pending_ok_ = client.busy();
                    return;
                }
                pending_ok_ = false;
                if (const auto entry = client.parameter()) {
                    if (entry->type == crsf::CRSF_FOLDER) {
                        client.enter(*entry);
                    } else if (entry->type == crsf::CRSF_COMMAND) {
                        edit_ = Edit::command;
                    } else if (entry->numeric() || entry->type == crsf::CRSF_TEXT_SELECTION) {
                        edit_ = Edit::value;
                        value_ = entry->value;
                    }
                }
            } else if (key == Key::up || key == Key::down) {
                client.move(key == Key::up ? -1 : 1);
            } else if (key == Key::ok_long) {
                client.refresh();
            }
        }
    }

    void render(const crsf::config::CompactClient& client, ui::Framebuffer& display,
                TimestampUs) const noexcept {
        namespace md = compact_crsf_menu_detail;
        namespace cfg = crsf::config;
        namespace tr = ui::tr;
        display.compact(false);
        display.clear();
        const bool devices = client.mode() == cfg::Mode::devices;
        const auto rows = client.rows();
        const auto count = devices ? client.device_count() : rows.size();
        const auto selected = devices ? device_ : client.selected_row();
        const auto heading = devices ? std::string_view{tr::crsf_devices} : client.title();
        display.text(0, 0, heading.substr(0, 21));
        if (count == 0) {
            display.small_text(0, 15, devices        ? tr::crsf_search
                                      : client.busy() ? tr::crsf_loading
                                                      : tr::menu_empty);
        }
        for (std::uint8_t i{}; i < count; ++i) {
            const int y = 12 + i * 10;
            const bool ink = i != selected;
            if (!ink) {
                display.rectangle(0, y - 1, ui::Framebuffer::width, 10);
            }
            if (devices) {
                display.text(1, y, client.device_name(i), ink);
                continue;
            }
            const auto& row = rows[i];
            std::array<char, 16> buffer;
            std::string_view text{row.value.data(), row.value_size};
            if (!ink && (edit_ != Edit::none || client.command() != cfg::Command::idle)) {
                if (const auto entry = client.parameter()) {
                    if (edit_ == Edit::value) {
                        text = cfg::compact_value(buffer, *entry, value_).substr(0, row.value.size());
                    }
                    const auto detail = entry->type == crsf::CRSF_COMMAND ? entry->text
                                                                         : entry->unit;
                    display.small_text(0, 51, detail.substr(0, 32));
                }
            }
            display.small_text(1, y + 1, {row.name.data(), row.name_size}, ink);
            display.small_text(ui::Framebuffer::width - static_cast<int>(text.size()) * 4,
                               y + 1, text, ink);
        }
        const char* help = md::error(client.error());
        if (edit_ == Edit::command || client.command() == cfg::Command::confirmation) {
            help = tr::crsf_confirm;
        } else if (client.command() != cfg::Command::idle) {
            help = tr::crsf_running;
        } else if (client.pending_write()) {
            help = tr::saving;
        } else if (edit_ == Edit::value) {
            help = tr::menu_help;
        } else if (help == nullptr) {
            help = client.busy() ? tr::crsf_loading : tr::crsf_help;
        }
        display.small_text(0, 58, help);
    }

  private:
    enum class Edit : std::uint8_t { none, value, command };

    std::int64_t value_{};
    std::uint8_t device_{};
    Edit edit_{};
    bool visible_{};
    bool pending_ok_{};
};

} // namespace coretx::firmware
