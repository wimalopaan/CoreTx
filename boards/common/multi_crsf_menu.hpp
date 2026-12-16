// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/crsf_menu.hpp"
#include <limits>
#ifdef CORETX_WEB_INPUT_HELP
#include "platform/web/crsf_input_help.hpp"
#endif

namespace coretx::firmware {

// Discovery never selects parameters; non-legacy clients need only one cache slot.
using CrsfDiscoveryClient = crsf::config::BasicClient<crsf::config::Limits{
    2, 256, tuning::crsf_remote_timeout_ms, tuning::crsf_remote_retries
#ifndef CORETX_LEGACY_RADIO
    , 1
#endif
    }>;

// The caller routes the shared parameter client exclusively over selected_link().
template <std::size_t N> class MultiCrsfMenu {
  public:
    static_assert(N > 0, "at least one link is required");
#ifdef CORETX_WEB_INPUT_HELP
    static_assert(N <= 32768, "web input identities support at most 32768 links");
#endif
    static constexpr std::size_t link_count = N;
    using Discoveries = std::array<CrsfDiscoveryClient*, link_count>;
    using ConstDiscoveries = std::array<const CrsfDiscoveryClient*, link_count>;

    struct Identity {
        std::size_t link{};
        std::uint8_t address{};
        constexpr bool operator==(const Identity&) const = default;
    };

    [[nodiscard]] bool visible() const noexcept { return visible_; }
    [[nodiscard]] bool editing() const noexcept { return active_ && menu_.editing(); }
    [[nodiscard]] std::optional<std::size_t> selected_link() const noexcept {
        if (background_) {
            return background_->link;
        }
        return active_ && !parked_view_ ? std::optional<std::size_t>{active_->link} : std::nullopt;
    }
    [[nodiscard]] std::optional<Identity> selected_device() const noexcept { return focus_; }
    [[nodiscard]] std::size_t device_count() const noexcept { return count_; }
    [[nodiscard]] std::optional<Identity> device(const std::size_t row) const noexcept {
        return row < count_ ? std::optional{devices_[row]} : std::nullopt;
    }

    // All calls in a menu session must supply the same discovery clients in link order.
    // The application alone routes shared frames to/from selected_link().
    void open(CrsfClient& shared, const Discoveries& clients, const TimestampUs now) noexcept {
#ifndef CORETX_LEGACY_RADIO
        if constexpr (CrsfClient::routed_cache) {
            stop_background(shared);
            leave(shared);
            focus_.reset();
            selected_ = first_ = 0;
            visible_ = true;
            for (auto* client : clients) {
                if (client) {
                    restart(*client, now);
                }
            }
            sync(shared, clients);
            return;
        }
#endif
        const auto cache_link = cache_link_;
        *this = {};
        cache_link_ = cache_link;
        visible_ = true;
        park(shared);
        for (auto* client : clients) {
            if (client) {
                client->open(now);
            }
        }
    }
    void close(CrsfClient& shared, const Discoveries& clients) noexcept {
#ifndef CORETX_LEGACY_RADIO
        if constexpr (CrsfClient::routed_cache) {
            prefetch_enabled_ = false;
            stop_background(shared);
            for (std::size_t link{}; link < link_count; ++link) {
                shared.mark_routed_stale(link);
                if (clients[link]) {
                    clients[link]->close();
                }
            }
        }
#endif
        cache_link_ = link_count;
        dismiss(shared, clients);
    }
    void finish_edit(CrsfClient& shared) noexcept {
        if (active_ && !connecting_) {
            menu_.finish_edit(shared);
        }
    }
    void suspend(CrsfClient& shared, const Discoveries& clients) noexcept {
        visible_ = false;
#ifndef CORETX_LEGACY_RADIO
        if constexpr (CrsfClient::routed_cache) {
            finish_edit(shared);
            if (active_ && !connecting_ && !shared.pending_write() &&
                shared.command() == crsf_menu_detail::cfg::Command::idle) {
                suspended_folder_ = shared.folder();
                park(shared);
                parked_view_ = true;
            }
            if (prefetch_enabled_) {
                return;
            }
        }
#endif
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
    void resume(CrsfClient& shared, const Discoveries& clients, const TimestampUs now) noexcept {
        visible_ = true;
#ifndef CORETX_LEGACY_RADIO
        if constexpr (CrsfClient::routed_cache) {
            if (active_) {
                stop_background(shared);
            }
            if (active_ && parked_view_) {
                parked_view_ = false;
                if (const auto* device = find_device(clients, *active_);
                    device && recent(*device, now) &&
                        shared.select_routed(*device, active_->link, true)) {
                    shared.enter(suspended_folder_);
                    connecting_ = false;
                } else {
                    begin_connection(shared, now);
                }
            }
        }
#endif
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
        sync(shared, clients);
    }
#ifndef CORETX_LEGACY_RADIO
    void service_background(CrsfClient& shared, const Discoveries& clients, const TimestampUs now,
                            const bool enabled) noexcept {
        if constexpr (CrsfClient::routed_cache) {
            if (!enabled) {
                if (prefetch_enabled_) {
                    prefetch_enabled_ = false;
                    stop_background(shared);
                    if (!visible_) {
                        for (auto* client : clients) {
                            if (client) pause(*client);
                        }
                    }
                }
                return;
            }
            prefetch_enabled_ = true;
            for (auto* client : clients) {
                if (client) {
                    restart(*client, now);
                }
            }
            if (active_ && !visible_ && !parked_view_ && !shared.pending_write() &&
                shared.command() == crsf_menu_detail::cfg::Command::idle) {
                suspended_folder_ = connecting_ ? 0 : shared.folder();
                park(shared);
                parked_view_ = true;
            }
            if ((active_ && (visible_ || !parked_view_)) ||
                shared.pending_write() || shared.command() != crsf_menu_detail::cfg::Command::idle) {
                return;
            }
            if (background_) {
                const auto* device = find_device(clients, *background_);
                const auto* selected = shared.selected_device();
                if (!device || !selected || !selected->same_identity(*device)) {
                    shared.transport_lost();
                } else if (shared.busy()) {
                    return;
                }
                stop_background(shared);
            }
            if (now - background_scan_ < DurationUs{50'000} && count_ != 0) {
                return;
            }
            background_scan_ = now;
            sync(shared, clients);
            for (std::size_t i{}; i < count_; ++i) {
                background_cursor_ %= count_;
                const auto identity = devices_[background_cursor_++];
                const auto* device = find_device(clients, identity);
                if (!device || !recent(*device, now) ||
                    shared.routed_complete(*device, identity.link)) {
                    continue;
                }
                if (shared.select_routed(*device, identity.link, false, true)) {
                    shared.prefetch(true);
                    background_ = identity;
                    return;
                }
            }
        }
    }
#endif
    [[nodiscard]] bool at_device_root() const noexcept { return visible_ && !active_; }
    [[nodiscard]] bool at_device_root(const CrsfClient&, const Discoveries&) const noexcept {
        return at_device_root();
    }
    [[nodiscard]] bool at_device_root(const CrsfClient&, const ConstDiscoveries&) const noexcept {
        return at_device_root();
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
        sync(shared, clients);
    }
    void handle(const Key key, CrsfClient& shared, const Discoveries& clients,
                const TimestampUs now) noexcept {
        namespace cfg = crsf_menu_detail::cfg;
        if (!visible_) {
            return;
        }
        sync(shared, clients);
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
#ifndef CORETX_LEGACY_RADIO
                        if constexpr (CrsfClient::routed_cache) {
                            (void)shared.select_routed(shared.device(i), active_->link);
                        } else
#endif
                        {
                            shared.select(i);
                        }
                        if (shared.mode() == cfg::Mode::parameters) {
                            cache_link_ = active_->link;
                            show_parameters(shared, now);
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
#ifndef CORETX_LEGACY_RADIO
            if constexpr (CrsfClient::routed_cache) {
                if (const auto* selected = shared.selected_device()) {
                    if (const auto* device = find_device(clients, *active_);
                        device && recent(*device, now) && !selected->same_identity(*device) &&
                            device->seen - selected->seen < DurationUs{0x80000000U}) {
                        shared.mark_routed_stale(active_->link, active_->address);
                        begin_connection(shared, now);
                        return;
                    }
                }
            }
#endif
            if (key == Key::cancel_long && !menu_.editing() && !shared.pending_write() &&
                shared.command() == cfg::Command::idle) {
                dismiss(shared, clients);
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
            dismiss(shared, clients);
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
            if (clients[identity.link] && clients[identity.link]->error() != cfg::Error::link) {
                active_ = identity;
#ifndef CORETX_LEGACY_RADIO
                if constexpr (CrsfClient::routed_cache) {
                    const auto* device = find_device(clients, identity);
                    if (device && recent(*device, now) &&
                        shared.select_routed(*device, identity.link, true)) {
                        background_.reset();
                        shared.prefetch(false);
                        show_parameters(shared, now);
                    } else {
                        stop_background(shared);
                        begin_connection(shared, now);
                    }
                } else
#endif
                {
                    if (identity.link == cache_link_ && use_cached(shared, *clients[identity.link])) {
                        show_parameters(shared, now);
                    } else {
                        cache_link_ = link_count;
                        begin_connection(shared, now);
                    }
                }
            }
        }
        focus_ = count_ == 0 ? std::nullopt : std::optional{devices_[selected_]};
        scroll();
    }
    void render(const CrsfClient& shared, const Discoveries& clients,
                coretx::ui::Framebuffer& display, const TimestampUs now,
                const bool active_header = false, const char* const navigation_help = nullptr,
                const bool touch = false) const noexcept {
        ConstDiscoveries constant{};
        for (std::size_t i{}; i < link_count; ++i) {
            constant[i] = clients[i];
        }
        render(shared, constant, display, now, active_header, navigation_help, touch);
    }
    void render(const CrsfClient& shared, const ConstDiscoveries& clients,
                coretx::ui::Framebuffer& display, const TimestampUs now,
                const bool active_header = false, const char* const navigation_help = nullptr,
                const bool touch = false) const noexcept {
        namespace md = crsf_menu_detail;
        const auto label = active_ ? link_name(active_->link) : LinkName{};
        const int badge_width = active_
            ? std::max(19, 1 + static_cast<int>(label.view().size()) * 6) : 0;
        const int badge_left = coretx::ui::Framebuffer::width - badge_width;
        if (active_ && !connecting_) {
            menu_.render(shared, display, now, active_header, navigation_help, touch, badge_width);
            badge(display, label.view(), badge_left, active_header);
            return;
        }
        display.compact(false);
        display.clear();
        if (active_header) {
            display.rectangle(0, md::header_y, coretx::ui::Framebuffer::width, md::row_height);
        }
        display.text(0, md::header_y, md::tr::crsf_devices, !active_header);
        if (active_) {
            badge(display, label.view(), badge_left, active_header);
            const bool lost = shared.error() == md::cfg::Error::link;
            const bool timed_out = (now - connecting_at_).count() >= 3'000'000U;
            if (!lost && !timed_out) {
                md::draw_spinner(display, now, badge_left, !active_header);
            }
            display.small_text(0, md::list_y, lost ? md::tr::crsf_link
                                             : timed_out ? md::tr::crsf_timeout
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
            const auto name = link_name(identity.link);
            display.text(1, y, name.view(), ink);
            const int name_end = std::max(22, 4 + static_cast<int>(name.view().size()) *
                                                    display.character_width());
            for (std::size_t i{}; i < current.device_count(); ++i) {
                const auto& device = current.device(i);
                if (device.address == identity.address) {
                    const auto columns = static_cast<std::size_t>(
                        std::max(0, coretx::ui::Framebuffer::width - name_end) /
                        display.character_width());
                    display.text(name_end, y, md::head({device.name.data(), device.name_length}, columns),
                                 ink);
                    break;
                }
            }
        }
        std::size_t failures{};
        for (std::size_t link{}; link < link_count; ++link) {
            if (clients[link] && clients[link]->error() == md::cfg::Error::link) {
                ++failures;
            }
        }
        if (failures) {
            constexpr int char_width = 4;
            const auto error_width = static_cast<int>(std::string_view{md::tr::crsf_link}.size()) *
                                     char_width;
            const int available = std::max(0, coretx::ui::Framebuffer::width - error_width);
            int x{};
            std::size_t shown{};
            for (std::size_t link{}; link < link_count; ++link) {
                if (!clients[link] || clients[link]->error() != md::cfg::Error::link) {
                    continue;
                }
                const auto name = link_name(link);
                const int width = static_cast<int>(name.view().size()) * char_width;
                const int prefix = shown ? char_width : 0;
                const int suffix = shown + 1 < failures ? char_width : 0;
                if (x + prefix + width + suffix > available) {
                    display.small_text(x, md::help_y, "+");
                    x += char_width;
                    break;
                }
                if (shown) {
                    display.small_text(x, md::help_y, "/");
                    x += char_width;
                }
                display.small_text(x, md::help_y, name.view());
                x += width;
                ++shown;
            }
            display.small_text(std::min(available, x + 2), md::help_y, md::tr::crsf_link);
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
    [[nodiscard]] coretx::ui::ValueInput value_input(const CrsfClient& shared) const {
        auto value = active_ && !connecting_ ? menu_.value_input(shared) : coretx::ui::ValueInput{};
        if (value.id) {
            value.id ^= input_link_bits(active_->link);
        }
        return value;
    }
    const char* submit_value(const std::int64_t value, CrsfClient& shared, const TimestampUs now) {
        return active_ && !connecting_ ? menu_.submit_value(value, shared, now)
                                       : crsf_menu_detail::tr::crsf_invalid;
    }
    [[nodiscard]] TextInput text_input(const CrsfClient& shared) const noexcept {
        auto value = active_ && !connecting_ ? menu_.text_input(shared) : TextInput{};
        if (value.id) {
            value.id ^= input_link_bits(active_->link);
        }
        return value;
    }
    const char* submit_text(const std::string_view text, CrsfClient& shared,
                            const TimestampUs now) noexcept {
        return active_ && !connecting_ ? menu_.submit_text(text, shared, now)
                                       : crsf_menu_detail::tr::crsf_invalid;
    }
#endif

  private:
#ifdef CORETX_WEB_INPUT_HELP
    [[nodiscard]] static std::uint32_t input_link_bits(const std::size_t link) noexcept {
        const auto index = static_cast<std::uint32_t>(link);
        return ((index & 0x7fU) << 25U) | ((index >> 7U) << 17U);
    }
#endif
    struct LinkName {
        std::array<char, std::numeric_limits<std::size_t>::digits10 + 3> buffer{};
        std::size_t start{};
        [[nodiscard]] std::string_view view() const noexcept {
            return {buffer.data() + start, buffer.size() - start};
        }
    };
    [[nodiscard]] static LinkName link_name(const std::size_t link) noexcept {
        LinkName result{};
        auto value = link;
        auto pos = result.buffer.size();
        std::size_t carry{1};
        // Convert the zero-based index to one-based digits without overflowing size_t.
        do {
            const auto digit = value % 10 + carry;
            value /= 10;
            carry = digit / 10;
            result.buffer[--pos] = static_cast<char>('0' + digit % 10);
        } while (value || carry);
        result.buffer[--pos] = 'M';
        result.start = pos;
        return result;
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
    static void badge(coretx::ui::Framebuffer& display, const std::string_view label, const int x,
                      const bool active_header) noexcept {
        display.rectangle(x, crsf_menu_detail::header_y, coretx::ui::Framebuffer::width - x,
                          crsf_menu_detail::row_height, !active_header);
        display.text(x + 1, crsf_menu_detail::header_y, label, active_header);
    }
    [[nodiscard]] bool use_cached(CrsfClient& shared,
                                  const CrsfDiscoveryClient& discovery) const noexcept {
        for (std::size_t i{}; i < discovery.device_count(); ++i) {
            const auto& device = discovery.device(i);
            if (device.address == active_->address) {
                return shared.select_cached(device);
            }
        }
        return false;
    }
    void show_parameters(CrsfClient& shared, const TimestampUs now) noexcept {
        connecting_ = false;
        menu_ = {};
        menu_.resume(shared, now);
    }
    void begin_connection(CrsfClient& shared, const TimestampUs now) noexcept {
        connecting_ = true;
        connecting_at_ = now;
        shared.open(now);
    }
    [[nodiscard]] static bool recent(const crsf::config::Device& device,
                                     const TimestampUs now) noexcept {
        // The RF service can timestamp a reply after the current UI tick began.
        return now - device.seen < DurationUs{3'000'000} ||
               device.seen - now < DurationUs{50'000};
    }
    [[nodiscard]] static const crsf::config::Device* find_device(const Discoveries& clients,
                                                              const Identity identity) noexcept {
        const auto* client = clients[identity.link];
        if (client && client->error() != crsf::config::Error::link) {
            for (std::size_t i{}; i < client->device_count(); ++i) {
                if (client->device(i).address == identity.address) {
                    return &client->device(i);
                }
            }
        }
        return nullptr;
    }
    void stop_background(CrsfClient& shared) noexcept {
#ifndef CORETX_LEGACY_RADIO
        if constexpr (CrsfClient::routed_cache) {
            if (background_) {
                shared.close();
                shared.prefetch(false);
                background_.reset();
            }
        }
#else
        (void)shared;
#endif
    }
    void park(CrsfClient& shared) noexcept {
        if constexpr (CrsfClient::routed_cache) {
            shared.close();
            return;
        }
        if (cache_link_ == link_count || shared.pending_write() ||
            shared.command() != crsf_menu_detail::cfg::Command::idle ||
            shared.error() == crsf_menu_detail::cfg::Error::link) {
            cache_link_ = link_count;
            shared.close();
        } else {
            shared.suspend();
        }
    }
    void leave(CrsfClient& shared) noexcept {
        park(shared);
        active_.reset();
        connecting_ = false;
        parked_view_ = false;
        menu_ = {};
    }
    void dismiss(CrsfClient& shared, const Discoveries& clients) noexcept {
        visible_ = false;
        if (active_) {
            leave(shared);
        } else if (!prefetch_enabled_) {
            shared.close();
        }
        for (auto* client : clients) {
            if (client && !prefetch_enabled_) {
                if constexpr (CrsfClient::routed_cache) {
                    pause(*client);
                } else {
                    client->close();
                }
            }
        }
    }
    void sync(CrsfClient& shared, const Discoveries& clients) noexcept {
        std::array<Identity, CrsfDiscoveryClient::maximum_devices * link_count> next{};
        std::size_t count{};
        for (std::size_t link{}; link < link_count; ++link) {
            if (!clients[link]) {
                continue;
            }
            const auto& current = *clients[link];
            for (std::size_t i{}; i < current.device_count(); ++i) {
                next[count++] = {link, current.device(i).address};
            }
        }
#ifndef CORETX_LEGACY_RADIO
        if constexpr (CrsfClient::routed_cache) {
            if (count != count_ || next != devices_) {
                const auto current = std::span{next}.first(count);
                for (const auto& previously : std::span{devices_}.first(count_)) {
                    if (std::ranges::find(current, previously) == current.end()) {
                        shared.mark_routed_stale(previously.link, previously.address);
                        if (background_ ? background_ == previously
                                        : active_ == previously && !parked_view_) {
                            shared.transport_lost();
                        }
                    }
                }
            }
        }
#else
        (void)shared;
#endif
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
    std::optional<Identity> background_{};
    TimestampUs connecting_at_{};
    TimestampUs background_scan_{};
    std::size_t count_{};
    std::size_t selected_{};
    std::size_t first_{};
    std::size_t cache_link_{link_count};
    std::size_t background_cursor_{};
    std::uint8_t suspended_folder_{};
    bool visible_{};
    bool connecting_{};
    bool prefetch_enabled_{};
    bool parked_view_{};
};

} // namespace coretx::firmware
