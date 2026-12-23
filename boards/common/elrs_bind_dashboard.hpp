// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/elrs_bind_transport.hpp"
#include "coretx/ui/input.hpp"
#include "coretx/ui/ui.hpp"

namespace coretx::firmware {

class ElrsBindDashboard {
    enum class Action : std::uint8_t {
        module, target, bind, read, edit, write, history, remember, remove, clear, count
    };
    enum class Mode : std::uint8_t { list, text, history, loading, confirm };

  public:
    [[nodiscard]] bool active() const noexcept {
        return mode_ != Mode::list || elrs_bind_transport.busy();
    }
    void reset() noexcept {
        if (elrs_bind_transport.busy()) elrs_bind_transport.cancel();
        *this = {};
    }

    template <typename History>
    void service(History& history) noexcept {
        if (mode_ == Mode::loading && !history.busy()) {
            mode_ = Mode::list;
            if (history.error() || !history.read(entry_, text_)) message_ = unavailable;
        }
    }

    template <typename History, typename Endpoint>
    bool handle(Key key, History& history, Endpoint endpoint, unsigned links) noexcept {
        if (key == Key::none) return false;
        if (key == Key::cancel || key == Key::cancel_long) {
            if (elrs_bind_transport.busy()) {
                elrs_bind_transport.cancel();
                return true;
            }
            if (mode_ == Mode::text && key == Key::cancel) {
                if (text_[cursor_] == '\0' && cursor_ > 0) --cursor_;
                std::fill(text_.begin() + cursor_, text_.end(), '\0');
                return true;
            }
            if (mode_ != Mode::list) {
                mode_ = Mode::list;
                return true;
            }
            return false;
        }
        if (elrs_bind_transport.busy() || mode_ == Mode::loading) return true;
        message_ = nullptr;
        if (mode_ == Mode::text) {
            edit(key);
            return true;
        }
        if (mode_ == Mode::history) {
            const auto count = history.count();
            if (count == 0 || history.busy()) return true;
            if (key == Key::up || key == Key::down) {
                entry_ = static_cast<std::uint8_t>((entry_ + count + (key == Key::up ? -1 : 1)) % count);
            } else if (key == Key::ok) {
                mode_ = row_ == Action::remove ? Mode::confirm : Mode::list;
                if (row_ == Action::history && !history.read(entry_, text_)) {
                    if (history.busy()) mode_ = Mode::loading;
                    else message_ = unavailable;
                }
            }
            return true;
        }
        if (mode_ == Mode::confirm) {
            if (key == Key::ok_long) {
                mode_ = Mode::list;
                if (row_ == Action::clear || row_ == Action::remove) {
                    const bool accepted = row_ == Action::clear ? history.clear() : history.remove(entry_);
                    if (!accepted) message_ = unavailable;
                } else if (const auto port = endpoint(link_, row_ == Action::bind
                                                           ? ElrsBindTarget::tx : target_);
                           port != nullptr) {
                    bool started{};
                    if (row_ == Action::bind) {
                        can_remember_ = false;
                        started = elrs_bind_transport.bind_tx(port);
                    } else {
                        const auto text = phrase();
                        std::array<std::uint8_t, 6> uid{};
                        started = ElrsBindTransport::parse_uid(text, uid)
                            ? elrs_bind_transport.write_uid(port, target_, uid)
                            : elrs_bind_transport.write_phrase(port, target_, text);
                        can_remember_ = started;
                    }
                    show_result_ = started;
                    if (!started) message_ = unavailable;
                } else {
                    message_ = no_link;
                }
            }
            return true;
        }

        if (key == Key::up || key == Key::down) {
            constexpr auto count = static_cast<unsigned>(Action::count);
            row_ = static_cast<Action>((static_cast<unsigned>(row_) + count +
                                        (key == Key::up ? count - 1 : 1)) % count);
        } else if (key == Key::ok) {
            switch (row_) {
            case Action::module:
                if (links != 0) link_ = static_cast<std::uint8_t>((link_ + 1U) % links);
                show_result_ = false;
                break;
            case Action::target:
                target_ = static_cast<ElrsBindTarget>((static_cast<unsigned>(target_) + 1U) % 3U);
                show_result_ = false;
                break;
            case Action::read:
                can_remember_ = false;
                if (const auto port = endpoint(link_, target_); port != nullptr) {
                    show_result_ = elrs_bind_transport.read_uid(port, target_);
                    if (!show_result_) message_ = unavailable;
                } else {
                    message_ = no_link;
                }
                break;
            case Action::edit:
                can_remember_ = false;
                cursor_ = 0;
                mode_ = Mode::text;
                break;
            case Action::write:
                if (phrase().empty()) {
                    message_ = empty;
                    break;
                }
                [[fallthrough]];
            case Action::bind:
            case Action::clear:
                mode_ = Mode::confirm;
                break;
            case Action::remove:
            case Action::history:
                if (history.count() == 0 || history.busy()) {
                    message_ = unavailable;
                } else {
                    entry_ = 0;
                    if (row_ == Action::history) can_remember_ = false;
                    mode_ = Mode::history;
                }
                break;
            case Action::remember:
                if (!can_remember_ || history.busy() || !elrs_bind_transport.write_transmitted() ||
                    !history.add(phrase())) {
                    message_ = unavailable;
                } else {
                    can_remember_ = false;
                }
                break;
            case Action::count:
                break;
            }
        } else if (key == Key::ok_long) {
            return false;
        }
        return true;
    }

    template <typename History>
    void render(ui::Framebuffer& display, const History& history, std::string_view link_label) const noexcept {
        display.clear();
        display.small_text(0, 0, ui::tr::menu_elrs_bind_dashboard);
        if (mode_ == Mode::text) {
            const auto offset = cursor_ / 24U * 24U;
            display.small_text(0, 16, {text_.data() + offset,
                                       std::min<std::size_t>(phrase().size() - offset, 24)});
            display.rectangle(static_cast<int>(cursor_ - offset) * 4, 22, 4, 1);
            display.small_text(0, 32, edit_keys);
            display.small_text(0, 42, end_text);
            return;
        }
        if (mode_ == Mode::confirm) {
            display.small_text(0, 18, actions[static_cast<unsigned>(row_)]);
            if (row_ == Action::write && target_ != ElrsBindTarget::tx) {
                display.small_text(0, 30, link_drops);
            }
            display.small_text(0, 52, confirm);
            return;
        }
        if (mode_ == Mode::history) {
            display.small_text(0, 18, actions[static_cast<unsigned>(row_)]);
            const std::array index{static_cast<char>('1' + entry_), '/',
                                   static_cast<char>('0' + history.count())};
            display.small_text(0, 29, {index.data(), index.size()});
            display.small_text(0, 52, pick_history);
            return;
        }
        const auto first = static_cast<unsigned>(row_) / 5U * 5U;
        for (unsigned i = first; i < first + 5U; ++i) {
            const int y = 10 + static_cast<int>(i - first) * 8;
            display.small_text(0, y, i == static_cast<unsigned>(row_) ? ">" : " ");
            display.small_text(6, y, actions[i]);
            if (static_cast<Action>(i) == Action::module) {
                const std::array module{'M', static_cast<char>('1' + link_)};
                display.small_text(76, y, {module.data(), module.size()});
                display.small_text(90, y, link_label);
            } else if (static_cast<Action>(i) == Action::target) {
                display.small_text(76, y, targets[static_cast<unsigned>(target_)]);
            } else if (static_cast<Action>(i) == Action::edit && !phrase().empty()) {
                display.small_text(76, y, "***");
            }
        }
        if (message_) {
            display.small_text(0, 58, message_);
        } else if (history.error()) {
            display.small_text(0, 58, storage_error);
        } else if (history.busy()) {
            display.small_text(0, 58, working);
        } else if (show_result_) {
            render_status(display);
        }
    }

    [[nodiscard]] unsigned link() const noexcept { return link_; }
    [[nodiscard]] bool engaged() const noexcept { return engaged_; }
    void engage() noexcept { engaged_ = true; }

  private:
#if defined(CORETX_LANGUAGE_DE)
    static constexpr std::array actions{"CRSF-Modul", "Ziel", "Binden (TX)", "UID lesen", "Phrase / UID",
        "Schreiben", "Verlauf laden", "In Verlauf speichern", "Eintrag loeschen", "Verlauf leeren"};
    static constexpr std::array targets{"TX", "RX", "TX+RX"};
    static constexpr auto unavailable = "Nicht verfuegbar";
    static constexpr auto no_link = "CRSF-Link nicht aktiv";
    static constexpr auto empty = "Phrase / UID fehlt";
    static constexpr auto storage_error = "Verlaufspeicher: Fehler";
    static constexpr auto edit_keys = "+/-: Zeichen OK: weiter";
    static constexpr auto end_text = "OK halten: fertig";
    static constexpr auto link_drops = "HF-Verbindung kann abbrechen";
    static constexpr auto confirm = "OK halten: bestaetigen";
    static constexpr auto pick_history = "AUF/AB: Auswahl OK: weiter";
    static constexpr auto working = "Bitte warten";
    static constexpr std::array statuses{"", "Bitte warten", "Gesendet", "Bestaetigt",
        "Keine Antwort", "Abgebrochen", "Unbestaetigt", "Nicht verf."};
#else
    static constexpr std::array actions{"CRSF module", "Target", "Bind (TX)", "Read UID", "Phrase / UID",
        "Write", "Load history", "Remember in history", "Delete entry", "Clear history"};
    static constexpr std::array targets{"TX", "RX", "TX+RX"};
    static constexpr auto unavailable = "Unavailable";
    static constexpr auto no_link = "CRSF link inactive";
    static constexpr auto empty = "Phrase / UID missing";
    static constexpr auto storage_error = "History storage error";
    static constexpr auto edit_keys = "+/-: char OK: next";
    static constexpr auto end_text = "Hold OK: done";
    static constexpr auto link_drops = "RF link may disconnect";
    static constexpr auto confirm = "Hold OK to confirm";
    static constexpr auto pick_history = "UP/DOWN: pick OK: continue";
    static constexpr auto working = "Please wait";
    static constexpr std::array statuses{"", "Please wait", "Sent", "Confirmed",
        "No response", "Cancelled", "Unconfirmed", "Unavailable"};
#endif

    [[nodiscard]] std::string_view phrase() const noexcept {
        return {text_.data(), std::char_traits<char>::length(text_.data())};
    }
    void edit(Key key) noexcept {
        if (key == Key::ok_long) {
            mode_ = Mode::list;
        } else if (key == Key::ok && text_[cursor_] != '\0' && cursor_ < 51) {
            ++cursor_;
        } else if (key == Key::up || key == Key::down) {
            auto& ch = text_[cursor_];
            if (ch == '\0') ch = key == Key::up ? 'A' : '0';
            else if (key == Key::up) ch = ch == '~' ? ' ' : static_cast<char>(ch + 1);
            else ch = ch == ' ' ? '~' : static_cast<char>(ch - 1);
        }
    }
    void render_status(ui::Framebuffer& display) const noexcept {
        constexpr std::string_view digits = "0123456789ABCDEF";
        const auto render_target = [&](ElrsBindTarget target, int x) {
            auto status = elrs_bind_transport.status(target);
            if (status == ElrsBindStatus::idle) return;
            std::array<char, 15> label{'T', 'X', ':'};
            if (target == ElrsBindTarget::rx) label[0] = 'R';
            if (const auto uid = elrs_bind_transport.uid(target)) {
                for (std::size_t i{}; i < uid->size(); ++i) {
                    label[3 + 2 * i] = digits[(*uid)[i] >> 4];
                    label[4 + 2 * i] = digits[(*uid)[i] & 15];
                }
            }
            display.small_text(x, 50, {label.data(), label[3] ? label.size() : 3U});
            if (status == ElrsBindStatus::timeout && elrs_bind_transport.write_transmitted(target)) {
                status = ElrsBindStatus::rejected;
            }
            display.small_text(x, 58, statuses[static_cast<unsigned>(status)]);
        };
        render_target(ElrsBindTarget::tx, 0);
        render_target(ElrsBindTarget::rx, 64);
    }

    std::array<char, 53> text_{};
    const char* message_{};
    Action row_{};
    Mode mode_{};
    ElrsBindTarget target_{ElrsBindTarget::tx};
    std::uint8_t entry_{}, cursor_{}, link_{};
    bool can_remember_{};
    bool engaged_{};
    bool show_result_{};
};

} // namespace coretx::firmware
