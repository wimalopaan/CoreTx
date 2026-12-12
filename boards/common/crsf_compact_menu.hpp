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

#if defined(CORETX_I6_PAGE_LCD) && CORETX_I6_PAGE_LCD && CORETX_CRSF
[[gnu::used, gnu::section(".kl16_early_rodata")]]
#endif
inline constexpr std::array<const char*, 8> errors{
    nullptr, tr::crsf_timeout, tr::crsf_invalid, tr::crsf_limit, tr::crsf_unsupported,
    tr::crsf_verify, tr::crsf_link, tr::crsf_invalid};

[[nodiscard]] inline const char* error(cfg::Error value) noexcept {
    return errors[static_cast<std::size_t>(value)];
}

[[nodiscard]] inline std::string_view option(std::string_view options, unsigned value) noexcept {
    while (value-- != 0) {
        const auto end = options.find(';');
        if (end == std::string_view::npos) {
            return {};
        }
        options.remove_prefix(end + 1U);
    }
    return options.substr(0, options.find(';'));
}

[[nodiscard]] inline std::string_view number(std::array<char, 16>& buffer, std::int64_t value,
                                             unsigned decimals) noexcept {
    auto digits = static_cast<std::uint32_t>(value < 0 ? -value : value);
    auto pos = buffer.size();
    unsigned place{};
    do {
        if (decimals != 0 && place == decimals) {
            buffer[--pos] = '.';
        }
        buffer[--pos] = static_cast<char>('0' + digits % 10U);
        digits /= 10U;
        ++place;
    } while (digits != 0 || place <= decimals);
    if (value < 0) {
        buffer[--pos] = '-';
    }
    return {buffer.data() + pos, buffer.size() - pos};
}
} // namespace compact_crsf_menu_detail

class CompactCrsfMenu {
  public:
    [[nodiscard]] bool visible() const noexcept { return visible_; }

    void open(crsf::config::CompactClient& client, TimestampUs now) noexcept {
        visible_ = true;
        edit_ = Edit::none;
        device_ = 0;
        client.open(now);
    }

    void close(crsf::config::CompactClient& client) noexcept {
        visible_ = false;
        edit_ = Edit::none;
        client.close();
    }

    void handle(Key key, crsf::config::CompactClient& client, TimestampUs now) noexcept {
        namespace cfg = crsf::config;
        if (!visible_ || key == Key::none) {
            return;
        }
        const bool back = key == Key::cancel || key == Key::cancel_long;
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
            if (key == Key::up || key == Key::down) {
                client.move(key == Key::up ? -1 : 1);
            } else if (key == Key::ok_long) {
                client.refresh();
            } else if (key == Key::ok) {
                if (const auto entry = client.parameter()) {
                    if (entry->type == crsf::CRSF_FOLDER) {
                        client.enter();
                    } else if (entry->type == crsf::CRSF_COMMAND) {
                        edit_ = Edit::command;
                    } else if (entry->numeric() || entry->type == crsf::CRSF_TEXT_SELECTION) {
                        edit_ = Edit::value;
                        value_ = entry->value;
                    }
                }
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
        constexpr auto columns = static_cast<std::size_t>(ui::Framebuffer::width / 4);
        const bool devices = client.mode() == cfg::Mode::devices;
        const auto entry = devices ? std::nullopt : client.parameter();
        const auto heading = devices ? std::string_view{tr::crsf_devices} : client.title();
        display.text(0, 0, heading.substr(0, 21));
        if (devices) {
            if (client.device_count() != 0) {
                display.text(0, 15, client.device_name(device_).substr(0, 21));
                display.number(126, 35, device_ + 1);
            } else {
                display.small_text(0, 15, tr::crsf_search);
            }
        } else {
            if (entry) {
                display.text(0, 15, entry->name.substr(0, 21));
                const auto value = edit_ == Edit::value ? value_ : entry->value;
                std::array<char, 16> buffer{};
                std::string_view text = entry->text;
                if (entry->numeric()) {
                    text = md::number(buffer, value, entry->decimals);
                    display.small_text(0, 39, entry->unit.substr(0, columns));
                } else if (entry->type == crsf::CRSF_TEXT_SELECTION) {
                    text = md::option(text, static_cast<unsigned>(value));
                } else if (entry->type == crsf::CRSF_FOLDER) {
                    text = ">";
                }
                display.small_text(0, 30, text.substr(0, columns));
            } else {
                display.small_text(0, 15, client.busy() ? tr::crsf_loading : tr::menu_empty);
            }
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
            help = tr::crsf_help;
        }
        display.small_text(0, 58, help);
    }

  private:
    enum class Edit : std::uint8_t { none, value, command };

    std::int64_t value_{};
    std::uint8_t device_{};
    Edit edit_{};
    bool visible_{};
};

} // namespace coretx::firmware
