// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/controls.hpp"
#include "coretx/radio/crsf_sensor_readings.hpp"
#include "coretx/radio/telemetry.hpp"
#include "coretx/ui/translation.hpp"
#include "coretx/ui/ui.hpp"

#include <algorithm>
#include <utility>

namespace coretx::firmware {

class TelemetryDashboard {
  public:
    constexpr void reset() noexcept { *this = {}; }
    [[nodiscard]] constexpr bool browsing() const noexcept { return features::x9e || browsing_; }

    template <typename Store>
    constexpr bool handle(const Key key, const std::span<const telemetry::Entry> entries,
                          Store& store, const crsf::SensorCatalog* catalog = nullptr) noexcept {
        if constexpr (!features::crsf_sensor_catalog) {
            catalog = nullptr;
        }
        if (!browsing()) {
            if (key != Key::ok || size(store.data().model.telemetry_dashboard, entries, catalog) == 0) {
                return false;
            }
            browsing_ = true;
            notice_ = nullptr;
            return true;
        }
        if (key == Key::none) {
            return true;
        }
        const auto& settings = store.data().model.telemetry_dashboard;
        if (features::crsf_sensor_catalog && detail_) {
            notice_ = nullptr;
            if (key == Key::cancel || key == Key::cancel_long) {
                select(detail_, settings, entries, catalog);
                detail_ = 0;
            } else if (const auto* group = catalog ? catalog->find(detail_) : nullptr) {
                const auto fields = crsf::sensor_reading_count(detail_, group->size);
                if (fields != 0) {
                    detail_selected_ = std::min(detail_selected_, fields - 1);
                    if (key == Key::up && detail_selected_ > 0) {
                        --detail_selected_;
                    } else if (key == Key::down && detail_selected_ + 1 < fields) {
                        ++detail_selected_;
                    } else if (key == Key::ok) {
                        toggle_pin(store, telemetry::crsf_field_id(detail_, detail_selected_));
                    }
                }
            }
            return true;
        }
        const auto count = size(settings, entries, catalog);
        if (features::crsf_sensor_catalog &&
            (key == Key::cancel_long || (features::x9e && key == Key::menu)) &&
            !moving_ && count != 0) {
            const auto id = at(settings, entries, catalog, std::min(selected_, count - 1));
            const bool field = telemetry::is_crsf_field(id);
            if (field || telemetry::is_crsf_group(id)) {
                detail_ = field ? telemetry::crsf_field_group(id) : id;
                detail_selected_ = field ? telemetry::crsf_field_index(id) : 0;
                detail_row_ = 0;
                notice_ = nullptr;
                return true;
            }
        }
        if (key == Key::cancel || key == Key::cancel_long) {
            if (moving_) {
                moving_ = false;
            } else if constexpr (features::x9e) {
                return false;
            } else {
                reset();
            }
            return true;
        }
        if (count == 0) {
            return !features::x9e;
        }
        selected_ = std::min(selected_, count - 1);
        notice_ = nullptr;
        const auto pins = pin_count(settings);
        if (key == Key::ok_long) {
            if constexpr (features::x9e) {
                if (selected_ >= pins) {
                    return false;
                }
            }
            moving_ = selected_ < pins && !moving_;
        } else if (key == Key::up || key == Key::down) {
            const auto limit = moving_ ? pins : count;
            const auto next = key == Key::up ? (selected_ == 0 ? 0 : selected_ - 1)
                                             : std::min(selected_ + 1, limit - 1);
            if (!moving_) {
                selected_ = next;
            } else if (next != selected_) {
                auto changed = settings;
                std::swap(changed.pins[selected_], changed.pins[next]);
                if (save(store, changed)) {
                    selected_ = next;
                }
            }
        } else if (key == Key::ok) {
            if (moving_) {
                moving_ = false;
            } else {
                const auto sensor = at(settings, entries, catalog, selected_);
                if (toggle_pin(store, sensor)) {
                    select(sensor, settings, entries, catalog);
                }
            }
        }
        return true;
    }

    template <std::size_t Capacity>
    constexpr void render(coretx::ui::Framebuffer& display,
                          const telemetry::DashboardSettings& settings,
                          const telemetry::FixedPool<Capacity>& pool, TimestampUs now,
                          const crsf::SensorCatalog* catalog = nullptr) noexcept {
        namespace tr = coretx::ui::tr;
        if constexpr (!features::crsf_sensor_catalog) {
            catalog = nullptr;
        }
        const auto entries = pool.entries();
        const auto columns = [&]() -> std::size_t {
            if constexpr (telemetry::dashboard_columns > 1) {
                if (std::ranges::any_of(settings.pins, telemetry::is_afhds_sensor) ||
                    std::ranges::any_of(entries, [](const auto& entry) {
                        return telemetry::is_afhds_sensor(telemetry::sensor_id(entry.key));
                    })) return 1;
            }
            return telemetry::dashboard_columns;
        }();
        const int column_width = coretx::ui::Framebuffer::width / static_cast<int>(columns);
        const auto count = size(settings, entries, catalog);
        const auto pins = pin_count(settings);
        display.clear();
        display.compact();
        if (features::crsf_sensor_catalog && detail_) {
            render_detail(display, settings, catalog, now);
            display.compact(false);
            return;
        }
        display.text(0, 0, tr::telemetry_page_title);
        if (pool.full() || (catalog && catalog->full())) {
            const std::string_view full{tr::telemetry_page_full};
            display.text(coretx::ui::Framebuffer::width - display.character_width() *
                             static_cast<int>(full.size()), 0, full);
        }
        if (count == 0) {
            display.text(0, 20, tr::telemetry_empty);
        } else {
            selected_ = std::min(selected_, count - 1);
            const auto rows = (count + columns - 1) / columns;
            first_row_ = std::min(first_row_, rows > visible_rows ? rows - visible_rows : 0);
            const auto row = selected_ / columns;
            if (row < first_row_) {
                first_row_ = row;
            } else if (row >= first_row_ + visible_rows) {
                first_row_ = row - visible_rows + 1;
            }
            for (std::size_t index = first_row_ * columns;
                 index < count && index < (first_row_ + visible_rows) * columns; ++index) {
                const auto id = at(settings, entries, catalog, index);
                const int x = static_cast<int>(index % columns) * column_width;
                const int y = 10 + 8 * static_cast<int>(index / columns - first_row_);
                const bool ink = !browsing() || index != selected_;
                if (!ink) {
                    display.rectangle(x, y - 1, column_width - 1, 8);
                }
                if (index < pins) {
                    display.text(x, y, "*", ink);
                }
                const int right = x + column_width - 3;
                if (telemetry::is_crsf_group(id) || telemetry::is_crsf_field(id)) {
                    if constexpr (features::crsf_sensor_catalog) {
                        if (telemetry::is_crsf_field(id)) {
                            render_field_pin(display, id, catalog, now, x + 4, right, y, ink);
                        } else {
                            const int label_end = render_group_label(display, id, x + 4, y, ink);
                            const auto* group = catalog ? catalog->find(id) : nullptr;
                            render_group_value(display, id, catalog, group, now, label_end, right, y, ink);
                        }
                    } else {
                        display.text(x + 4, y, "CRSF", ink);
                        render_value(display, nullptr, right, y, now, ink);
                    }
                } else {
                    render_label(display, id, x + 4, y, ink);
                    const auto entry = std::find_if(entries.begin(), entries.end(), [id](const auto& item) {
                        return telemetry::sensor_id(item.key) == id;
                    });
                    render_value(display, entry == entries.end() ? nullptr : &*entry, right, y, now, ink);
                }
            }
            const auto chosen = at(settings, entries, catalog, selected_);
            const bool group_selected = features::crsf_sensor_catalog &&
                (telemetry::is_crsf_group(chosen) || telemetry::is_crsf_field(chosen));
            const auto help = moving_ ? tr::telemetry_move
                              : !browsing() ? tr::telemetry_browse
                              : !group_selected ? tr::telemetry_pin
                              : selected_ < pins ? (features::x9e ? tr::telemetry_x9e_group_pin_help
                                                                 : tr::telemetry_group_pin_help)
                              : (features::x9e ? tr::telemetry_x9e_group_help
                                               : tr::telemetry_group_help);
            display.text(0, 58, notice_ ? notice_ : help);
            if (features::x9e || catalog) {
                if (first_row_ > 0) {
                    render_scroll_arrow(display, coretx::ui::Framebuffer::width - 10, true);
                }
                if (first_row_ + visible_rows < rows) {
                    render_scroll_arrow(display, coretx::ui::Framebuffer::width - 4, false);
                }
            }
        }
        display.compact(false);
    }

  private:
    inline static constexpr std::size_t visible_rows = telemetry::dashboard_rows;

    static constexpr void render_scroll_arrow(coretx::ui::Framebuffer& display,
                                              int x, bool up) noexcept {
        for (int offset = 0; offset <= 2; ++offset) {
            const int y = 59 + (up ? offset : 2 - offset);
            display.pixel(x - offset, y);
            display.pixel(x + offset, y);
        }
    }

    static constexpr std::size_t pin_count(const telemetry::DashboardSettings& settings) noexcept {
        return static_cast<std::size_t>(
            std::find(settings.pins.begin(), settings.pins.end(), 0) - settings.pins.begin());
    }
    static constexpr bool pinned(const telemetry::DashboardSettings& settings,
                                 telemetry::SensorId id) noexcept {
        return std::find(settings.pins.begin(), settings.pins.end(), id) != settings.pins.end();
    }
    static constexpr bool listed(const telemetry::Entry& entry,
                                 std::span<const telemetry::Entry> entries) noexcept {
        if (entry.key.source != telemetry::Source::afhds2a ||
            entry.key.quantity != telemetry::Quantity::receiver_voltage ||
            entry.key.afhds_type != telemetry::afhds_no_type) return true;
        return std::none_of(entries.begin(), entries.end(), [&](const auto& other) {
            return other.key.source == telemetry::Source::afhds2a &&
                   other.key.afhds_type == 0x00 && other.key.instance == entry.key.instance;
        });
    }
    static constexpr std::size_t size(const telemetry::DashboardSettings& settings,
                                      std::span<const telemetry::Entry> entries,
                                      const crsf::SensorCatalog* catalog) noexcept {
        auto count = pin_count(settings);
        for (const auto& entry : entries) {
            count += listed(entry, entries) &&
                     (!catalog || entry.key.source < telemetry::Source::crsf) &&
                     !pinned(settings, telemetry::sensor_id(entry.key));
        }
        if (catalog) {
            for (const auto& group : catalog->groups()) {
                count += !pinned(settings, group.id);
            }
        }
        return count;
    }
    static constexpr telemetry::SensorId at(const telemetry::DashboardSettings& settings,
                                             std::span<const telemetry::Entry> entries,
                                             const crsf::SensorCatalog* catalog,
                                             std::size_t index) noexcept {
        const auto pins = pin_count(settings);
        if (index < pins) {
            return settings.pins[index];
        }
        index -= pins;
        for (const auto& entry : entries) {
            const auto id = telemetry::sensor_id(entry.key);
            if (listed(entry, entries) && (!catalog || entry.key.source < telemetry::Source::crsf) &&
                !pinned(settings, id) && index-- == 0) {
                return id;
            }
        }
        if (catalog) {
            for (const auto& group : catalog->groups()) {
                if (!pinned(settings, group.id) && index-- == 0) {
                    return group.id;
                }
            }
        }
        return 0;
    }
    [[gnu::noinline]] constexpr void select(telemetry::SensorId id,
                                            const telemetry::DashboardSettings& settings,
                                            std::span<const telemetry::Entry> entries,
                                            const crsf::SensorCatalog* catalog) noexcept {
        const auto count = size(settings, entries, catalog);
        selected_ = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (at(settings, entries, catalog, i) == id) {
                selected_ = i;
                return;
            }
        }
    }
    template <typename Store>
    constexpr bool toggle_pin(Store& store, telemetry::SensorId id) noexcept {
        auto changed = store.data().model.telemetry_dashboard;
        for (std::size_t i = 0; i < changed.pins.size(); ++i) {
            if (changed.pins[i] == id) {
                for (auto j = i + 1; j < changed.pins.size(); ++j) {
                    changed.pins[j - 1] = changed.pins[j];
                }
                changed.pins.back() = 0;
                return save(store, changed);
            }
            if (changed.pins[i] == 0) {
                changed.pins[i] = id;
                return save(store, changed);
            }
        }
        notice_ = coretx::ui::tr::telemetry_pins_full;
        return false;
    }
    template <typename Store>
    constexpr bool save(Store& store, const telemetry::DashboardSettings& changed) noexcept {
        auto& settings = store.data().model.telemetry_dashboard;
        const auto old = settings;
        settings = changed;
        if (store.save()) {
            return true;
        }
        settings = old;
        const auto message = store.message();
        notice_ = message ? message : coretx::ui::tr::bad_request;
        return false;
    }
    static constexpr void render_label(coretx::ui::Framebuffer& display, telemetry::SensorId id,
                                       int x, int y, bool ink) noexcept {
        using enum telemetry::Quantity;
        if (telemetry::is_afhds_sensor(id)) {
            display.text(x, y, "AF", ink);
            constexpr static char labels[][7] = {
                "Volt", "Temp", "RPM", "ExtV", "Cell", "Amp", "?", "?",
                "Head", "VSpd", "COG", "Sats", "AccX", "AccY", "AccZ",
                "Roll", "Pitch", "Yaw", "VSpd", "GSpd", "Dist", "Arm", "Mode",
                "Lat", "Lon", "GPSAlt", "Alt", "Alt", "SNR", "Noise", "RSSI", "?"
            };
            const auto type = telemetry::afhds_sensor_type(id);
            const auto index = type <= 0x16 ? type : type >= 0x80 && type <= 0x83 ? type - 0x80 + 23 :
                               type >= 0xF9 && type <= 0xFC ? type - 0xF9 + 27 : 31;
            const std::string_view label{labels[index]};
            display.text(x + 20, y, label, ink);
            display.unsigned_number(x + 54, y, static_cast<std::uint8_t>(id), ink);
            return;
        }
        const auto source = telemetry::sensor_source(id);
        if (source == static_cast<unsigned>(telemetry::Source::afhds2a)) {
            display.text(x, y, "AF", ink);
        } else if (source == static_cast<unsigned>(telemetry::Source::local)) {
            display.text(x, y, "TX", ink);
        } else {
            display.text(x, y, "C", ink);
            display.unsigned_number(x + 16, y,
                                    static_cast<unsigned>(source) -
                                        static_cast<unsigned>(telemetry::Source::crsf) + 1,
                                    ink);
        }
        const auto label = [&]() -> std::string_view {
            switch (telemetry::sensor_quantity(id)) {
            case transmitter_voltage: return "Batt";
            case receiver_voltage: return "RX";
            case flight_battery_voltage: return "Batt";
            case current: return "Amp";
            case consumption: return "Cons";
            case temperature: return "Temp";
            case rpm: return "RPM";
            case rssi: return "RSSI";
            case snr: return "SNR";
            case link_quality: return "LQ";
            case receiver_error: return "Err";
            case cell_voltage_sum: return "Sum";
            case cell_voltage_minimum: return "Cell";
            case battery_remaining: return "Batt%";
            }
            return "?";
        }();
        display.text(x + 20, y, label, ink);
        const auto instance = static_cast<std::uint8_t>(id - 1);
        if (instance != 0) {
            display.unsigned_number(x + 54, y, instance, ink);
        }
    }
    static constexpr void render_value(coretx::ui::Framebuffer& display,
                                       const telemetry::Entry* entry, int right, int y,
                                       TimestampUs now, bool ink) noexcept {
        using enum telemetry::Unit;
        if (!entry || !entry->fresh(now)) {
            display.text(right - 8, y, "--", ink);
            return;
        }
        if (entry->key.source == telemetry::Source::afhds2a &&
            entry->key.afhds_type != telemetry::afhds_no_type) {
            std::string_view suffix{};
            unsigned decimals{};
            const auto type = entry->key.afhds_type;
            if (type == 0x00 || type == 0x03 || type == 0x04) {
                suffix = "V";
                decimals = 3;
            } else if (type == 0x05) {
                suffix = "A";
                decimals = 3;
            } else if (type == 0x01) {
                suffix = "C";
                decimals = 1;
            } else if (type == 0x02) {
                suffix = "rpm";
            } else if (type == 0x80 || type == 0x81) {
                decimals = 7;
            } else if (type == 0x08 || type == 0x0A ||
                       (type >= 0x0F && type <= 0x11)) {
                suffix = "deg";
                decimals = 2;
            } else if (type == 0x09 || type == 0x12 || type == 0x13) {
                suffix = "m/s";
                decimals = 2;
            } else if (type >= 0x0C && type <= 0x0E) {
                suffix = "m/s2";
                decimals = 2;
            } else if (type == 0x14 || type == 0x82 || type == 0x83 || type == 0xF9) {
                suffix = "m";
                decimals = 2;
            } else if (type >= 0xFA && type <= 0xFC) {
                suffix = "dB";
            }
            right -= 4 * static_cast<int>(suffix.size());
            display.text(right, y, suffix, ink);
            auto magnitude = entry->value < 0 ? 0U - static_cast<std::uint32_t>(entry->value)
                                               : static_cast<std::uint32_t>(entry->value);
            for (unsigned i{}; i < decimals; ++i) {
                display.unsigned_number(right, y, magnitude % 10, ink);
                right -= 4;
                magnitude /= 10;
            }
            if (decimals) {
                display.text(right - 4, y, ".", ink);
                right -= 4;
            }
            display.unsigned_number(right, y, magnitude, ink);
            if (entry->value < 0) {
                int digits = 1;
                for (auto number = magnitude; number >= 10; number /= 10) ++digits;
                display.text(right - 4 * digits - 4, y, "-", ink);
            }
            return;
        }
        const auto unit = telemetry::unit(entry->key.quantity);
        const std::string_view suffix =
            unit == millivolt ? " V" : unit == milliamp ? " A" : unit == milliamp_hour ? "mAh"
            : unit == dbm ? " dBm" : unit == db ? " dB" : unit == percent ? "%"
            : unit == rpm ? " RPM" : unit == decicelsius ? " C" : "";
        right -= 4 * static_cast<int>(suffix.size());
        display.text(right, y, suffix, ink);
        const auto scale = unit == millivolt || unit == milliamp ? 1000
                         : unit == decicelsius ? 10 : 1;
        if (scale != 1) {
            const auto fraction = entry->value % scale * 10 / scale;
            display.unsigned_number(right, y,
                                    static_cast<std::uint32_t>(fraction < 0 ? -fraction : fraction),
                                    ink);
            display.text(right - 8, y, ".", ink);
            right -= 8;
            if (entry->value < 0 && entry->value > -scale) {
                display.text(right - 8, y, "-", ink);
            }
        }
        display.number(right, y, entry->value / scale, ink);
    }

    static constexpr int render_group_label(coretx::ui::Framebuffer& display, telemetry::SensorId id,
                                            int x, int y, bool ink = true,
                                            std::string_view field = {}) noexcept {
        const unsigned link = static_cast<unsigned>(telemetry::group_link(id)) + 1;
        display.text(x, y, "C", ink);
        x += link < 10 ? 8 : link < 100 ? 12 : 16;
        display.unsigned_number(x, y, link, ink);
        x += 4;
        const std::string_view name = crsf::sensor_name(id);
        if (field.empty() || (name.size() <= 4 && field.size() > name.size() && field.size() <= 7)) {
            display.text(x, y, name, ink);
            x += 4 * static_cast<int>(name.size());
            if (!field.empty()) {
                x += 4;
            }
        }
        display.text(x, y, field, ink);
        x += 4 * static_cast<int>(field.size());
        const auto instance = telemetry::group_instance(id);
        const auto type = telemetry::group_type(id);
        if (type == crsf::CRSF_FRAMETYPE_TEMP && (instance == 0xEC || instance == 0xEE)) {
            display.text(x + 4, y, instance == 0xEC ? "RX" : "TX", ink);
            x += 12;
        } else if (crsf::sensor_detail::has_source(type)) {
            x += (instance < 10 ? 8 : instance < 100 ? 12 : 16);
            display.unsigned_number(x, y, instance, ink);
        }
        return x + 4;
    }

    static constexpr int render_reading_index(coretx::ui::Framebuffer& display,
                                              unsigned index, int left, int y,
                                              bool ink = true) noexcept {
        if (index != 0) {
            left += index < 10 ? 4 : 8;
            display.unsigned_number(left, y, index, ink);
            left += 4;
        }
        return left;
    }

    static constexpr void render_reading(coretx::ui::Framebuffer& display,
                                         const crsf::SensorReading& reading, int left,
                                         int right, int y, bool ink = true) noexcept {
        const auto put = [&](std::string_view text) {
            const int width = 4 * static_cast<int>(text.size());
            if (right - width >= left) {
                display.text(right - width, y, text, ink);
            }
        };
        if (!reading.valid) {
            put("--");
            return;
        }
        if (!reading.text.empty()) {
            std::array<char, coretx::ui::Framebuffer::width / 4> text{};
            std::size_t size{};
            for (const auto value : reading.text) {
                if (value == 0 || right - 4 * static_cast<int>(size + 1) < left || size == text.size()) {
                    break;
                }
                text[size++] = value >= 32 && value <= 126 ? static_cast<char>(value) : '?';
            }
            put({text.data(), size});
            return;
        }
        const std::string_view unit = crsf::sensor_unit(reading.unit);
        std::array<char, 20> value{};
        auto pos = value.end();
        for (auto it = unit.rbegin(); it != unit.rend(); ++it) {
            *--pos = *it;
        }
        if (!unit.empty()) {
            *--pos = ' ';
        }
        auto magnitude = reading.magnitude;
        unsigned digits{};
        do {
            if (digits != 0 && digits == reading.digits) {
                *--pos = '.';
            }
            *--pos = static_cast<char>('0' + magnitude % 10);
            magnitude /= 10;
            ++digits;
        } while (magnitude != 0 || digits <= reading.digits);
        if (reading.negative) {
            *--pos = '-';
        }
        put({pos, value.end()});
    }

    static constexpr void render_group_value(coretx::ui::Framebuffer& display, telemetry::SensorId id,
                                             const crsf::SensorCatalog* catalog,
                                             const crsf::SensorCatalog::Group* group, TimestampUs now,
                                             int left, int right, int y, bool ink) noexcept {
        if (!group || !group->fresh(now)) {
            render_reading(display, {}, left, right, y, ink);
            return;
        }
        const auto data = catalog->payload(*group);
        auto summary = crsf::sensor_reading(id, data, 0);
        if (summary.valid && telemetry::group_type(id) == crsf::CRSF_FRAMETYPE_CELLS &&
            telemetry::group_instance(id) < 128) {
            auto minimum = crsf::sensor_reading(id, data, 1);
            summary.unit = minimum.unit = crsf::sensor_detail::Unit::none;
            summary.digits = minimum.digits = 1;
            summary.magnitude /= 100;
            minimum.magnitude /= 100;
            const int divider = right - (minimum.magnitude < 100 ? 16 : 20);
            display.text(right - 4, y, "V", ink);
            render_reading(display, minimum, divider, right - 4, y, ink);
            display.text(divider - 4, y, "/", ink);
            right = divider - 4;
        }
        render_reading(display, summary, left, right, y, ink);
    }

    static constexpr void render_field_pin(coretx::ui::Framebuffer& display, telemetry::SensorId pin,
                                          const crsf::SensorCatalog* catalog, TimestampUs now,
                                          int x, int right, int y, bool ink) noexcept {
        const auto id = telemetry::crsf_field_group(pin);
        const auto* group = catalog ? catalog->find(id) : nullptr;
        auto reading = crsf::sensor_reading(id, group ? catalog->payload(*group)
                                                       : std::span<const std::uint8_t>{},
                                            telemetry::crsf_field_index(pin));
        reading.valid &= group && group->fresh(now);
        int left = render_group_label(display, id, x, y, ink, reading.label);
        left = render_reading_index(display, reading.index, left, y, ink);
        render_reading(display, reading, left, right, y, ink);
    }

    inline static constexpr std::size_t mode_line_chars =
        (coretx::ui::Framebuffer::width - 26) / 4;
    static constexpr std::size_t detail_rows(telemetry::SensorId id, std::size_t size) noexcept {
        if (telemetry::group_type(id) == crsf::CRSF_FRAMETYPE_FLIGHT_MODE && size > 1) {
            return (size - 2) / mode_line_chars + 1;
        }
        return crsf::sensor_reading_count(id, size);
    }

    constexpr void render_detail(coretx::ui::Framebuffer& display,
                                  const telemetry::DashboardSettings& settings,
                                  const crsf::SensorCatalog* catalog,
                                  TimestampUs now) noexcept {
        namespace tr = coretx::ui::tr;
        constexpr int width = coretx::ui::Framebuffer::width;
        render_group_label(display, detail_, 0, 0);
        const auto* group = catalog ? catalog->find(detail_) : nullptr;
        if (!group) {
            display.text(0, 20, "--");
        } else {
            const auto data = catalog->payload(*group);
            const auto count = detail_rows(detail_, data.size());
            const auto fields = crsf::sensor_reading_count(detail_, data.size());
            const bool mode = telemetry::group_type(detail_) == crsf::CRSF_FRAMETYPE_FLIGHT_MODE;
            if (fields != 0) {
                detail_selected_ = std::min(detail_selected_, fields - 1);
                const auto last_start = count > visible_rows ? count - visible_rows : 0;
                detail_row_ = std::min(std::min(detail_row_, last_start), detail_selected_);
                if (detail_selected_ >= detail_row_ + visible_rows) {
                    detail_row_ = detail_selected_ - visible_rows + 1;
                }
            }
            for (auto row = detail_row_; row < count && row < detail_row_ + visible_rows; ++row) {
                auto reading = crsf::sensor_reading(detail_, data, mode ? 0 : row);
                if (mode && !reading.text.empty()) {
                    const auto offset = row * mode_line_chars;
                    reading.text = reading.text.subspan(
                        offset, std::min(mode_line_chars, reading.text.size() - offset));
                    if (row != 0) {
                        reading.label = {};
                    }
                }
                const int y = 10 + 8 * static_cast<int>(row - detail_row_);
                const bool ink = row != detail_selected_;
                if (!ink) {
                    display.rectangle(0, y - 1, width, 8);
                }
                if ((!mode || row == 0) && pinned(settings, telemetry::crsf_field_id(detail_, row))) {
                    display.text(0, y, "*", ink);
                }
                display.text(4, y, reading.label, ink);
                const int left = render_reading_index(
                    display, reading.index, 4 * static_cast<int>(reading.label.size()) + 8, y, ink);
                reading.valid &= group->fresh(now);
                render_reading(display, reading, left, width - 2, y, ink);
            }
            if (detail_row_ != 0) {
                render_scroll_arrow(display, width - 10, true);
            }
            if (detail_row_ + visible_rows < count) {
                render_scroll_arrow(display, width - 4, false);
            }
        }
        display.text(0, 58, notice_ ? notice_ : tr::telemetry_detail_help);
    }

    const char* notice_{};
    telemetry::SensorId detail_{};
    std::size_t selected_{}, first_row_{}, detail_row_{}, detail_selected_{};
    bool browsing_{}, moving_{};
};

} // namespace coretx::firmware
