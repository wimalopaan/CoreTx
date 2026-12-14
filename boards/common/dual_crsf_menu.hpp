// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/crsf_menu.hpp"
#ifdef CORETX_WEB_INPUT_HELP
#include "platform/web/crsf_input_help.hpp"
#endif

namespace coretx::firmware {

// Two IDs and one cache slot avoid BasicClient's large direct-cache saved-tree allocation.
// Discovery never selects parameters.
using CrsfDiscoveryClient = crsf::config::BasicClient<crsf::config::Limits{
    2, 256, tuning::crsf_remote_timeout_ms, tuning::crsf_remote_retries, 1}>;

// The caller routes the shared parameter client exclusively over selected_link().
class DualCrsfMenu {
  public:
    static constexpr std::size_t link_count = 3;
    using Discoveries = std::array<CrsfDiscoveryClient*, link_count>;
    using ConstDiscoveries = std::array<const CrsfDiscoveryClient*, link_count>;

    struct Identity {
        std::uint8_t link{};
        std::uint8_t address{};
        constexpr bool operator==(const Identity&) const = default;
    };

    [[nodiscard]] bool visible() const noexcept { return visible_; }
    [[nodiscard]] bool editing() const noexcept { return active_ && menu_.editing(); }
    [[nodiscard]] std::optional<std::size_t> selected_link() const noexcept {
        return active_ ? std::optional<std::size_t>{active_->link} : std::nullopt;
    }
    [[nodiscard]] std::optional<Identity> selected_device() const noexcept { return focus_; }
    [[nodiscard]] std::size_t device_count() const noexcept { return count_; }
    [[nodiscard]] Identity device(const std::size_t row) const noexcept { return devices_[row]; }

    // All calls in a menu session must supply the same discovery clients in link order.
    // The application alone routes shared frames to/from selected_link().
    void open(CrsfClient& shared, CrsfDiscoveryClient& m1, CrsfDiscoveryClient& m2,
              const TimestampUs now) noexcept {
        open(shared, {&m1, &m2, nullptr}, now);
    }
    void open(CrsfClient& shared, CrsfDiscoveryClient& m1, CrsfDiscoveryClient& m2,
              CrsfDiscoveryClient& m3, const TimestampUs now) noexcept {
        open(shared, {&m1, &m2, &m3}, now);
    }
    void open(CrsfClient& shared, const Discoveries& clients, const TimestampUs now) noexcept {
        *this = {};
        visible_ = true;
        shared.close();
        for (auto* client : clients) {
            if (client) {
                client->open(now);
            }
        }
    }
    void close(CrsfClient& shared, CrsfDiscoveryClient& m1, CrsfDiscoveryClient& m2) noexcept {
        close(shared, {&m1, &m2, nullptr});
    }
    void close(CrsfClient& shared, CrsfDiscoveryClient& m1, CrsfDiscoveryClient& m2,
               CrsfDiscoveryClient& m3) noexcept {
        close(shared, {&m1, &m2, &m3});
    }
    void close(CrsfClient& shared, const Discoveries& clients) noexcept {
        visible_ = false;
        active_.reset();
        menu_ = {};
        shared.close();
        for (auto* client : clients) {
            if (client) {
                client->close();
            }
        }
    }
    void finish_edit(CrsfClient& shared, CrsfDiscoveryClient&, CrsfDiscoveryClient&) noexcept {
        finish_edit(shared);
    }
    void finish_edit(CrsfClient& shared, CrsfDiscoveryClient&, CrsfDiscoveryClient&,
                     CrsfDiscoveryClient&) noexcept {
        finish_edit(shared);
    }
    void finish_edit(CrsfClient& shared) noexcept {
        if (active_ && !connecting_) {
            menu_.finish_edit(shared);
        }
    }
    void suspend(CrsfClient& shared, CrsfDiscoveryClient& m1, CrsfDiscoveryClient& m2) noexcept {
        suspend(shared, {&m1, &m2, nullptr});
    }
    void suspend(CrsfClient& shared, CrsfDiscoveryClient& m1, CrsfDiscoveryClient& m2,
                 CrsfDiscoveryClient& m3) noexcept {
        suspend(shared, {&m1, &m2, &m3});
    }
    void suspend(CrsfClient& shared, const Discoveries& clients) noexcept {
        visible_ = false;
        if (active_ && !connecting_) {
            menu_.suspend(shared);
        } else if (active_) {
            pause(shared);
        }
        for (auto* client : clients) {
            if (client) {
                pause(*client);
            }
        }
    }
    void resume(CrsfClient& shared, CrsfDiscoveryClient& m1, CrsfDiscoveryClient& m2,
                const TimestampUs now) noexcept {
        resume(shared, {&m1, &m2, nullptr}, now);
    }
    void resume(CrsfClient& shared, CrsfDiscoveryClient& m1, CrsfDiscoveryClient& m2,
                CrsfDiscoveryClient& m3, const TimestampUs now) noexcept {
        resume(shared, {&m1, &m2, &m3}, now);
    }
    void resume(CrsfClient& shared, const Discoveries& clients, const TimestampUs now) noexcept {
        visible_ = true;
        if (active_ && !connecting_) {
            menu_.resume(shared, now);
        } else if (active_) {
            restart(shared, now);
            connecting_at_ = now;
        }
        for (auto* client : clients) {
            if (client) {
                restart(*client, now);
            }
        }
        sync(clients);
    }
    [[nodiscard]] bool at_device_root(const CrsfClient&, const CrsfDiscoveryClient&,
                                      const CrsfDiscoveryClient&) const noexcept {
        return visible_ && !active_;
    }
    [[nodiscard]] bool at_device_root(const CrsfClient&, const CrsfDiscoveryClient&,
                                      const CrsfDiscoveryClient&,
                                      const CrsfDiscoveryClient&) const noexcept {
        return visible_ && !active_;
    }
    void back(CrsfClient& shared, CrsfDiscoveryClient& m1, CrsfDiscoveryClient& m2,
              const TimestampUs now) noexcept {
        back(shared, {&m1, &m2, nullptr}, now);
    }
    void back(CrsfClient& shared, CrsfDiscoveryClient& m1, CrsfDiscoveryClient& m2,
              CrsfDiscoveryClient& m3, const TimestampUs now) noexcept {
        back(shared, {&m1, &m2, &m3}, now);
    }
    void back(CrsfClient& shared, const Discoveries& clients, const TimestampUs now) noexcept {
        if (!visible_ || !active_) {
            return;
        }
        if (connecting_ || shared.error() == crsf_menu_detail::cfg::Error::link) {
            leave(shared);
        } else {
            menu_.back(shared, now);
            if (shared.view_mode() != crsf_menu_detail::cfg::Mode::parameters) {
                leave(shared);
            }
        }
        sync(clients);
    }
    void handle(const Key key, CrsfClient& shared, CrsfDiscoveryClient& m1, CrsfDiscoveryClient& m2,
                const TimestampUs now) noexcept {
        handle(key, shared, {&m1, &m2, nullptr}, now);
    }
    void handle(const Key key, CrsfClient& shared, CrsfDiscoveryClient& m1, CrsfDiscoveryClient& m2,
                CrsfDiscoveryClient& m3, const TimestampUs now) noexcept {
        handle(key, shared, {&m1, &m2, &m3}, now);
    }
    void handle(const Key key, CrsfClient& shared, const Discoveries& clients,
                const TimestampUs now) noexcept {
        namespace cfg = crsf_menu_detail::cfg;
        if (!visible_) {
            return;
        }
        sync(clients);
        if (active_) {
            if (connecting_) {
                if (key == Key::cancel || key == Key::cancel_long) {
                    leave(shared);
                    return;
                }
                if (shared.error() == cfg::Error::link) {
                    return;
                }
                for (std::size_t i{}; i < shared.device_count(); ++i) {
                    if (shared.device(i).address == active_->address) {
                        shared.select(i);
                        if (shared.mode() == cfg::Mode::parameters) {
                            connecting_ = false;
                            menu_ = {};
                            menu_.resume(shared, now);
                        }
                        break;
                    }
                }
                return;
            }
            if (shared.error() == cfg::Error::link &&
                (key == Key::cancel || key == Key::cancel_long)) {
                leave(shared);
                return;
            }
            menu_.handle(key, shared, now);
            if (!menu_.visible()) {
                close(shared, clients);
            } else if (shared.view_mode() != cfg::Mode::parameters) {
                leave(shared);
            }
            return;
        }
        if (key == Key::cancel || key == Key::cancel_long) {
            close(shared, clients);
        } else if (key == Key::up && selected_ != 0) {
            --selected_;
        } else if (key == Key::down && selected_ + 1U < count_) {
            ++selected_;
        } else if (key == Key::ok_long) {
            for (auto* client : clients) {
                if (client && client->error() == cfg::Error::link) {
                    client->open(now);
                }
            }
        } else if (key == Key::ok && count_ != 0) {
            const auto identity = devices_[selected_];
            if (clients[identity.link]->error() != cfg::Error::link) {
                active_ = identity;
                connecting_ = true;
                connecting_at_ = now;
                shared.open(now);
            }
        }
        focus_ = count_ == 0 ? std::nullopt : std::optional{devices_[selected_]};
        scroll();
    }
    void render(const CrsfClient& shared, const CrsfDiscoveryClient& m1,
                const CrsfDiscoveryClient& m2, coretx::ui::Framebuffer& display,
                const TimestampUs now, const bool active_header = false,
                const char* const navigation_help = nullptr,
                const bool touch = false) const noexcept {
        render(shared, {&m1, &m2, nullptr}, display, now, active_header, navigation_help, touch);
    }
    void render(const CrsfClient& shared, const CrsfDiscoveryClient& m1,
                const CrsfDiscoveryClient& m2, const CrsfDiscoveryClient& m3,
                coretx::ui::Framebuffer& display, const TimestampUs now,
                const bool active_header = false, const char* const navigation_help = nullptr,
                const bool touch = false) const noexcept {
        render(shared, {&m1, &m2, &m3}, display, now, active_header, navigation_help, touch);
    }
    void render(const CrsfClient& shared, const ConstDiscoveries& clients,
                coretx::ui::Framebuffer& display, const TimestampUs now,
                const bool active_header = false, const char* const navigation_help = nullptr,
                const bool touch = false) const noexcept {
        namespace md = crsf_menu_detail;
        if (active_ && !connecting_) {
            menu_.render(shared, display, now, active_header, navigation_help, touch);
            badge(display, active_->link, active_header);
            return;
        }
        display.compact(false);
        display.clear();
        if (active_header) {
            display.rectangle(0, md::header_y, coretx::ui::Framebuffer::width, md::row_height);
        }
        display.text(0, md::header_y, md::tr::crsf_devices, !active_header);
        if (active_) {
            badge(display, active_->link, active_header);
            display.small_text(0, md::list_y,
                               shared.error() == md::cfg::Error::link ? md::tr::crsf_link
                               : (now - connecting_at_).count() >= 3'000'000U
                                   ? md::tr::crsf_timeout
                                   : md::tr::crsf_loading);
            if (touch) {
                display.small_text_centered(md::footer_split,
                                            coretx::ui::Framebuffer::width - md::footer_split,
                                            md::help_y, md::tr::touch_back);
            }
            return;
        }
        if (count_ == 0) {
            display.small_text(0, md::list_y, md::tr::crsf_search);
        }
        for (std::size_t row{first_}; row < count_ && row < first_ + md::cfg::visible_rows; ++row) {
            const auto identity = devices_[row];
            if (!clients[identity.link]) {
                continue;
            }
            const auto& current = *clients[identity.link];
            const auto y = md::list_y + static_cast<int>(row - first_) * md::row_height;
            const bool ink = row != selected_;
            if (!ink) {
                display.rectangle(0, y - 1, coretx::ui::Framebuffer::width, md::row_height);
            }
            display.text(1, y, link_name(identity.link), ink);
            for (std::size_t i{}; i < current.device_count(); ++i) {
                const auto& device = current.device(i);
                if (device.address == identity.address) {
                    const auto columns = static_cast<std::size_t>(
                        (coretx::ui::Framebuffer::width - 22) / display.character_width());
                    display.text(22, y, md::head({device.name.data(), device.name_length}, columns),
                                 ink);
                    break;
                }
            }
        }
        unsigned failed{};
        for (std::size_t link{}; link < link_count; ++link) {
            if (clients[link] && clients[link]->error() == md::cfg::Error::link) {
                failed |= 1U << link;
            }
        }
        if (failed) {
            constexpr const char* labels[]{"", "M1", "M2", "M1/M2", "M3", "M1/M3",
                                            "M2/M3", "M1/M2/M3"};
            const int failures = ((failed & 1U) != 0) + ((failed & 2U) != 0) +
                                 ((failed & 4U) != 0);
            display.small_text(0, md::help_y, labels[failed]);
            display.small_text(failures * 14, md::help_y, md::tr::crsf_link);
        } else if (touch) {
            display.small_text_centered(0, md::footer_split, md::help_y, md::tr::touch_edit_ok);
            display.small_text_centered(md::footer_split,
                                        coretx::ui::Framebuffer::width - md::footer_split,
                                        md::help_y, md::tr::touch_back);
        } else {
            display.small_text(0, md::help_y,
                               navigation_help ? navigation_help : md::tr::crsf_help);
        }
    }
#ifdef CORETX_WEB_INPUT_HELP
    [[nodiscard]] coretx::ui::ValueInput value_input(const CrsfClient& shared,
                                                     const CrsfDiscoveryClient&,
                                                     const CrsfDiscoveryClient&) const {
        return value_input(shared);
    }
    [[nodiscard]] coretx::ui::ValueInput value_input(const CrsfClient& shared,
                                                     const CrsfDiscoveryClient&,
                                                     const CrsfDiscoveryClient&,
                                                     const CrsfDiscoveryClient&) const {
        return value_input(shared);
    }
    [[nodiscard]] coretx::ui::ValueInput value_input(const CrsfClient& shared) const {
        auto value = active_ && !connecting_ ? menu_.value_input(shared) : coretx::ui::ValueInput{};
        if (value.id) {
            value.id ^= std::uint32_t{active_->link} * 0x02000000U;
        }
        return value;
    }
    const char* submit_value(const std::int64_t value, CrsfClient& shared, CrsfDiscoveryClient&,
                             CrsfDiscoveryClient&, const TimestampUs now) {
        return submit_value(value, shared, now);
    }
    const char* submit_value(const std::int64_t value, CrsfClient& shared, CrsfDiscoveryClient&,
                             CrsfDiscoveryClient&, CrsfDiscoveryClient&, const TimestampUs now) {
        return submit_value(value, shared, now);
    }
    const char* submit_value(const std::int64_t value, CrsfClient& shared, const TimestampUs now) {
        return active_ && !connecting_ ? menu_.submit_value(value, shared, now)
                                       : crsf_menu_detail::tr::crsf_invalid;
    }
    [[nodiscard]] TextInput text_input(const CrsfClient& shared, const CrsfDiscoveryClient&,
                                       const CrsfDiscoveryClient&) const noexcept {
        return text_input(shared);
    }
    [[nodiscard]] TextInput text_input(const CrsfClient& shared, const CrsfDiscoveryClient&,
                                       const CrsfDiscoveryClient&,
                                       const CrsfDiscoveryClient&) const noexcept {
        return text_input(shared);
    }
    [[nodiscard]] TextInput text_input(const CrsfClient& shared) const noexcept {
        auto value = active_ && !connecting_ ? menu_.text_input(shared) : TextInput{};
        if (value.id) {
            value.id ^= std::uint32_t{active_->link} * 0x02000000U;
        }
        return value;
    }
    const char* submit_text(const std::string_view text, CrsfClient& shared, CrsfDiscoveryClient&,
                            CrsfDiscoveryClient&, const TimestampUs now) noexcept {
        return submit_text(text, shared, now);
    }
    const char* submit_text(const std::string_view text, CrsfClient& shared, CrsfDiscoveryClient&,
                            CrsfDiscoveryClient&, CrsfDiscoveryClient&,
                            const TimestampUs now) noexcept {
        return submit_text(text, shared, now);
    }
    const char* submit_text(const std::string_view text, CrsfClient& shared,
                            const TimestampUs now) noexcept {
        return active_ && !connecting_ ? menu_.submit_text(text, shared, now)
                                       : crsf_menu_detail::tr::crsf_invalid;
    }
#endif

  private:
    [[nodiscard]] static const char* link_name(const std::size_t link) noexcept {
        constexpr const char* names[]{"M1", "M2", "M3"};
        return names[link];
    }
    template <typename Client> static void pause(Client& current) noexcept {
        namespace cfg = crsf_menu_detail::cfg;
        if (current.mode() != cfg::Mode::closed && !current.pending_write() &&
            current.command() == cfg::Command::idle && current.error() == cfg::Error::none) {
            current.suspend();
        }
    }
    template <typename Client>
    static void restart(Client& current, const TimestampUs now) noexcept {
        if (current.mode() == crsf_menu_detail::cfg::Mode::closed) {
            current.resume(now);
        }
    }
    static void badge(coretx::ui::Framebuffer& display, const std::uint8_t link,
                      const bool active_header) noexcept {
        const auto x = coretx::ui::Framebuffer::width - 19;
        display.rectangle(x, crsf_menu_detail::header_y, 19, crsf_menu_detail::row_height,
                          !active_header);
        display.text(x + 1, crsf_menu_detail::header_y, link_name(link), active_header);
    }
    void leave(CrsfClient& shared) noexcept {
        shared.close();
        active_.reset();
        connecting_ = false;
        menu_ = {};
    }
    void sync(const Discoveries& clients) noexcept {
        std::array<Identity, CrsfDiscoveryClient::maximum_devices * link_count> next{};
        std::size_t count{};
        for (std::uint8_t link{}; link < link_count; ++link) {
            if (!clients[link]) {
                continue;
            }
            const auto& current = *clients[link];
            for (std::size_t i{}; i < current.device_count(); ++i) {
                next[count++] = {link, current.device(i).address};
            }
        }
        devices_ = next;
        count_ = count;
        selected_ = count_ == 0 ? 0 : std::min(selected_, count_ - 1);
        if (focus_) {
            for (std::size_t i{}; i < count_; ++i) {
                if (devices_[i] == *focus_) {
                    selected_ = i;
                    break;
                }
            }
        }
        focus_ = count_ == 0 ? std::nullopt : std::optional{devices_[selected_]};
        scroll();
    }
    void scroll() noexcept {
        if (selected_ < first_) {
            first_ = selected_;
        }
        if (selected_ >= first_ + crsf_menu_detail::cfg::visible_rows) {
            first_ = selected_ - crsf_menu_detail::cfg::visible_rows + 1;
        }
    }

    CrsfMenu menu_{};
    std::array<Identity, CrsfDiscoveryClient::maximum_devices * link_count> devices_{};
    std::optional<Identity> focus_{};
    std::optional<Identity> active_{};
    TimestampUs connecting_at_{};
    std::size_t count_{};
    std::size_t selected_{};
    std::size_t first_{};
    bool visible_{};
    bool connecting_{};
};

} // namespace coretx::firmware
