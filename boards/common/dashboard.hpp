// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/controls.hpp"
#include "boards/common/radio_settings.hpp"
#include "boards/common/switch_names.hpp"
#include "boards/common/telemetry_adapters.hpp"
#include "coretx/radio/telemetry.hpp"
#include "coretx/ui/translation.hpp"
#include "coretx/ui/ui.hpp"
#include "coretx/version.hpp"
#include "boards/common/storage_probe.hpp"

#ifdef CORETX_SHOW_BUILD_REVISION
#include "coretx_build_revision.hpp"
#endif

namespace coretx::firmware {

inline constexpr auto overview_channel_count = Model{}.dashboard_channels.size();

struct OverviewLayout {
    static constexpr bool positional_switches = features::x9e && CORETX_ALTERNATE_LABELS;
    static constexpr int left = 0;
    static constexpr int right = coretx::ui::Framebuffer::width - 1;
    static constexpr int character_width = 4;
    static constexpr int character_height = 6;
    static constexpr int voltage_y = 0;
    static constexpr int extra_width = coretx::ui::Framebuffer::width - 128;
    static constexpr int rx_label_x = 48 + extra_width / 3;
    static constexpr int tx_voltage_right = rx_label_x - character_width - 1;
    static constexpr int rx_voltage_right = 92 + extra_width * 2 / 3;
    static constexpr int unavailable_width = 2 * character_width;
    static constexpr int voltage_fraction_width = 3 * character_width;
    static constexpr int voltage_decimal_offset = voltage_fraction_width + character_width;
    static constexpr int channel_heading_y = voltage_y + character_height + 1;
    static constexpr int model_y = channel_heading_y;
    static constexpr int model_overflow_y = model_y + character_height;
    static constexpr int link_stats_left = 32;
    static constexpr int link_stats_width = 44;
    static constexpr int link_stats_spacing = link_stats_width + 2 * character_width;
    static constexpr std::size_t model_name_characters = 12;
    static constexpr int signal_label_x = 96 + extra_width * 2 / 3;
    static constexpr int percent_x = right - character_width;
    static constexpr int channel_spacing =
        coretx::ui::Framebuffer::width / static_cast<int>(overview_channel_count);
    static constexpr int bar_width = channel_spacing / 2;
    static constexpr int bar_left = (channel_spacing - bar_width) / 2;
    static constexpr int bar_top = (features::x9e || features::pocket)
                                       ? model_overflow_y + character_height + 1
                                       : channel_heading_y + character_height + 3;
    static constexpr int bar_height = channel_heading_y + character_height + 3 + 28 - bar_top -
                                      (positional_switches ? character_height : 0);
    static constexpr int border_width = 1;
    static constexpr int bar_right = bar_left + bar_width - border_width;
    static constexpr int bar_bottom = bar_top + bar_height - border_width;
    static constexpr int zero_y = bar_top + bar_height / 2;
    static constexpr int zero_padding = 2;
    static constexpr int zero_left = bar_left - zero_padding;
    static constexpr int fill_padding = 2;
    static constexpr int fill_left = bar_left + fill_padding;
    static constexpr int fill_width = bar_width - 2 * fill_padding;
    static constexpr int negative_fill_y = zero_y + border_width;
    static constexpr int maximum_fill_height = bar_bottom - negative_fill_y;
    static constexpr int channel_label_y = bar_bottom + 2;
    static constexpr int logical_switches_y = coretx::ui::Framebuffer::height - character_height;
    static constexpr int switches_y =
        logical_switches_y - (positional_switches ? 2 : 1) * character_height;
    static constexpr int switch_spacing =
        coretx::ui::Framebuffer::width / static_cast<int>(physical_switch_count);
    static constexpr int logical_switch_spacing =
        coretx::ui::Framebuffer::width / static_cast<int>(legacy_logical_switch_count);
    static constexpr int message_y = 24;
};

enum class ArmingIndicator : std::uint8_t { hidden, unknown, disarmed, armed };

constexpr void render_channel_heading(coretx::ui::Framebuffer& display, const int y,
                                      const ArmingIndicator arming) noexcept {
    display.text(0, y, coretx::ui::tr::output_channels);
    if (arming != ArmingIndicator::hidden) {
        constexpr auto x = (std::string_view{coretx::ui::tr::output_channels}.size() + 1) *
                           OverviewLayout::character_width;
        display.text(static_cast<int>(x), y, arming == ArmingIndicator::armed ? "ARM"
                                               : arming == ArmingIndicator::disarmed ? "DISARM"
                                                                                   : "---");
    }
}

static_assert((OverviewLayout::channel_label_y + OverviewLayout::character_height) <=
              OverviewLayout::switches_y);

struct SystemLayout {
    static constexpr int label_x = 0;
    static constexpr int title_y = 0;
    static constexpr int row_spacing = 8;
    static constexpr int radio_board_y = title_y + row_spacing;
    static constexpr int storage_y = radio_board_y + row_spacing;
    static constexpr int value_x = 32;
    static constexpr int storage_error_y = storage_y + row_spacing;
    static constexpr int board_name_x = coretx::ui::Framebuffer::width * 3 / 4;
    static constexpr int calibration_y = 39;
    static constexpr int calibration_value_x = 48;
    static constexpr int input_y = calibration_y + row_spacing;
    static constexpr int watchdog_y = input_y + row_spacing;
    static constexpr int number_right = coretx::ui::Framebuffer::width - 1;
};

struct MessageLayout {
    static constexpr int input_x = 0;
    static constexpr int left = 3;
    static constexpr int title_y = 3;
    static constexpr int detail_y = 20;
};

struct CalibrationLayout {
    static constexpr int left = MessageLayout::left;
    static constexpr int title_y = MessageLayout::title_y;
    static constexpr int instructions_y = 18;
    static constexpr int row_spacing = 10;
    static constexpr int throttle_y = instructions_y + row_spacing;
    static constexpr int capture_y = 43;
    static constexpr int cancel_y = capture_y + row_spacing;
    static constexpr int range_label_x = 0;
    static constexpr int range_axis_x = coretx::ui::Framebuffer::width / 2;
    static constexpr int range_first_y = 14;
    static constexpr int range_row_spacing = 8;
    static constexpr int first_column_rows = features::x9e ? 4 : Diagnostics::calibration_rows;
    static constexpr int second_column_rows = Diagnostics::calibration_rows - first_column_rows;
    static constexpr int range_width = coretx::ui::Framebuffer::width / (features::x9e ? 2 : 1);
    static constexpr int sample_right = features::x9e ? 42 : 53;
    static constexpr int minimum_right = features::x9e ? 72 : 90;
    static constexpr int maximum_right = range_width - 1;
    static constexpr int screen_right = coretx::ui::Framebuffer::width - 1;
    static constexpr int page_separator_x = screen_right - 2 * OverviewLayout::character_width;
};
static_assert((CalibrationLayout::range_first_y +
               (std::max(CalibrationLayout::first_column_rows,
                         CalibrationLayout::second_column_rows) - 1) *
                   CalibrationLayout::range_row_spacing +
               OverviewLayout::character_height) <= coretx::ui::Framebuffer::height);

struct SystemInfo {
    StorageProbeState storage_state{};
    I2cError storage_error{};
    std::uint8_t storage_addresses{};
    const char* calibration_label{};
    std::uint32_t watchdog_resets{};
    const char* input_label{};
    std::string_view board_name{"I6X"};
    std::uint32_t watchdog_fault{};
};

constexpr void render_system(const SystemInfo& system, coretx::ui::Framebuffer& display) noexcept {
    using Layout = SystemLayout;
    display.compact();
    display.text(Layout::label_x, Layout::title_y, coretx::ui::tr::system_info);
#ifdef CORETX_SHOW_BUILD_REVISION
    constexpr std::string_view revision{build_revision};
    constexpr auto character_width = OverviewLayout::character_width;
    constexpr auto revision_x = coretx::ui::Framebuffer::width -
                                static_cast<int>(revision.size()) * character_width;
    constexpr auto version_right = revision_x - character_width;
    constexpr auto version = coretx::firmware_version;
    constexpr auto version_digits = version < 10 ? 1 : version < 100 ? 2 :
                                    version < 1000 ? 3 : version < 10000 ? 4 : 5;
    display.text(version_right - (version_digits + 3) * character_width, Layout::title_y, "FW");
    display.unsigned_number(version_right, Layout::title_y, version);
    display.text(revision_x, Layout::title_y, revision);
#else
    display.text(Layout::board_name_x, Layout::title_y, "FW");
    display.unsigned_number(coretx::ui::Framebuffer::width - 1, Layout::title_y,
                            coretx::firmware_version);
#endif
    display.text(Layout::label_x, Layout::radio_board_y, coretx::ui::tr::radio_board);
    if (system.watchdog_fault != 0) {
        constexpr std::string_view digits{"0123456789ABCDEF"};
        const auto fault = system.watchdog_fault;
        const std::array<char, 6> code{'F', digits[(fault >> 12) & 15U], digits[(fault >> 8) & 15U],
                                       ':', digits[(fault >> 4) & 15U],  digits[fault & 15U]};
        display.text(Layout::board_name_x, Layout::radio_board_y, {code.data(), code.size()});
    } else {
        display.text(Layout::board_name_x, Layout::radio_board_y, system.board_name);
    }
    display.text(Layout::label_x, Layout::storage_y, features::sd_storage ? "SD" : "EEPROM");
    switch (system.storage_state) {
    case StorageProbeState::idle:
        display.text(Layout::value_x, Layout::storage_y, coretx::ui::tr::not_started);
        break;
    case StorageProbeState::scanning:
        display.text(Layout::value_x, Layout::storage_y, coretx::ui::tr::scanning);
        break;
    case StorageProbeState::not_found:
        display.text(Layout::value_x, Layout::storage_y, coretx::ui::tr::not_found);
        break;
    case StorageProbeState::failed:
        display.text(Layout::value_x, Layout::storage_y,
                     features::sd_storage ? coretx::ui::tr::storage_sd_error_short
                                          : coretx::ui::tr::i2c_error);
        if constexpr (!features::sd_storage) {
            display.text(Layout::label_x, Layout::storage_error_y, error_message(system.storage_error));
        }
        break;
    case StorageProbeState::found: {
        if constexpr (features::sd_storage) {
            display.text(Layout::value_x, Layout::storage_y, "CORETX.DAT");
            break;
        }
        constexpr std::string_view found = coretx::ui::tr::eeprom_found;
        display.text(Layout::value_x, Layout::storage_y, found);
        std::array<char, 7> address{'0', 'x', '5', 0, ' ', '+', '0'};
        for (char digit = '0'; digit < '8'; ++digit) {
            if ((system.storage_addresses & (1U << (digit - '0'))) != 0) {
                if (address[3] == 0) address[3] = digit;
                else ++address[6];
            }
        }
        if (address[3] != 0) {
            constexpr auto x = Layout::value_x + (static_cast<int>(found.size()) + 1) *
                                                   OverviewLayout::character_width;
            display.text(x, Layout::storage_y, {address.data(), address[6] == '0' ? 4U : 7U});
        }
        break;
    }
    }
    display.text(Layout::label_x, Layout::calibration_y, coretx::ui::tr::calibration_status);
    display.text(Layout::calibration_value_x, Layout::calibration_y,
                 !system.calibration_label ? coretx::ui::tr::need_cal
                                                     : system.calibration_label);
    display.text(Layout::label_x, Layout::input_y, coretx::ui::tr::input_status);
    display.text(Layout::value_x, Layout::input_y,
                 !system.input_label ? coretx::ui::tr::status_ok : system.input_label);
    display.text(Layout::label_x, Layout::watchdog_y, coretx::ui::tr::watchdog_resets);
    display.unsigned_number(Layout::number_right, Layout::watchdog_y, system.watchdog_resets);
    display.compact(false);
}

template <std::size_t Capacity>
constexpr void overview_voltage(const telemetry::FixedPool<Capacity>& pool, const telemetry::Key key,
                                coretx::ui::Framebuffer& display, const int right,
                                const TimestampUs now, const bool automatic = true) noexcept {
    using Layout = OverviewLayout;
    const auto entry = [&]() constexpr {
        const telemetry::Entry* selected = pool.find(key);
        if (automatic && ((key.quantity == telemetry::Quantity::receiver_voltage) ||
                          (key.quantity == telemetry::Quantity::flight_battery_voltage))) {
            if constexpr (features::telemetry_dashboard) {
                if (selected && !selected->overview) {
                    selected = nullptr;
                }
            }
            for (const auto& candidate : pool.entries()) {
                if ((candidate.key.source == key.source) &&
                    (candidate.key.quantity == key.quantity) &&
                    (!features::telemetry_dashboard || candidate.overview) &&
                    (!selected || (candidate.key.instance < selected->key.instance))) {
                    selected = &candidate;
                }
            }
        }
        return selected;
    }();
    if (!entry || !entry->fresh(now)) {
        display.text(right - Layout::unavailable_width, Layout::voltage_y, "--");
        return;
    }
    constexpr std::int32_t maximum_mv = features::crsf_cells ? 999'999 : 99'999;
    const auto value = std::clamp(entry->value, std::int32_t{0}, maximum_mv) / 10;
    display.number(right - Layout::voltage_decimal_offset, Layout::voltage_y, value / 100);
    display.text(right - Layout::voltage_decimal_offset, Layout::voltage_y, ".");
    const std::array<char, 3> tail{static_cast<char>('0' + ((value / 10) % 10)),
                                   static_cast<char>('0' + (value % 10)), 'V'};
    display.text(right - Layout::voltage_fraction_width, Layout::voltage_y,
                 {tail.data(), tail.size()});
}

inline constexpr auto overview_switch_order = [] {
    std::array<std::size_t, switch_count> order{};
    for (std::size_t i{}; i < order.size(); ++i) order[i] = i;
    if constexpr (OverviewLayout::positional_switches) {
        std::ranges::sort(order, {}, [](const std::size_t i) {
            const auto name = switch_names[i];
            if (name.size() >= 2 && (name[0] == 'L' || name[0] == 'R') &&
                name[1] >= '0' && name[1] <= '9') {
                const int number = name[1] - '0';
                return (name[0] == 'L' ? 0 : 100) +
                       (name.size() == 3 ? 10 * number + (name[2] - '0') : number);
            }
            return 200 + static_cast<int>(i);
        });
    }
    return order;
}();

constexpr void render_physical_switches(coretx::ui::Framebuffer& display,
                                        const std::array<SwitchPosition, switch_count>& positions,
                                        const std::uint32_t active,
                                        const std::uint32_t available) noexcept {
    using Layout = OverviewLayout;
    const auto active_count = std::popcount(active);
    const auto spacing = active_count > static_cast<int>(physical_switch_count)
                             ? coretx::ui::Framebuffer::width / active_count
                             : Layout::switch_spacing;
    int x{};
    int y = Layout::switches_y;
    if constexpr (Layout::positional_switches) {
        int width{};
        for (const auto i : overview_switch_order) {
            if (active & (1U << i)) {
                width += (static_cast<int>(switch_names[i].size()) + 1) * Layout::character_width;
            }
        }
        if (width <= coretx::ui::Framebuffer::width) y += Layout::character_height;
    }
    for (const auto i : overview_switch_order) {
        if ((active & (1U << i)) == 0) {
            continue;
        }
        const auto position = positions[i];
        const auto indicator = ((available & (1U << i)) == 0) ? '?'
                               : position == SwitchPosition::up   ? '^'
                               : position == SwitchPosition::down ? 'v'
                               : position == SwitchPosition::middle
                                   ? '-'
                                   : static_cast<char>('1' + (static_cast<int>(position) - 2));
        const auto full = switch_names[i];
        if constexpr (Layout::positional_switches) {
            const auto name_width = static_cast<int>(full.size()) * Layout::character_width;
            const auto width = name_width + Layout::character_width;
            if (x + width > coretx::ui::Framebuffer::width) {
                x = 0;
                y += Layout::character_height;
            }
            display.text(x, y, full);
            display.text(x + name_width, y, {&indicator, 1});
            x += width;
            continue;
        }
        // Use the mixer switch names, with lowercase letters for potentiometers (VRA -> a).
        const auto name = i < 4                    ? static_cast<char>('A' + i)
                          : full.starts_with("VR") ? static_cast<char>(full.back() - 'A' + 'a')
                                                   : full.back();
        const std::array<char, 2> label{name, indicator};
        if (spacing < Layout::switch_spacing) {
            display.text(x, y, {label.data(), 1});
            const int marker =
                position == SwitchPosition::up       ? 0
                : position == SwitchPosition::middle ? Layout::character_height / 2
                : position == SwitchPosition::down
                    ? Layout::character_height - 1
                    : (static_cast<int>(position) - static_cast<int>(SwitchPosition::pos1)) *
                          (Layout::character_height - 1) /
                          (static_cast<int>(SwitchPosition::pos6) -
                           static_cast<int>(SwitchPosition::pos1));
            if (indicator == '?') {
                display.rectangle(x + spacing - 1, y, 1, Layout::character_height);
            } else {
                display.rectangle(x + spacing - 1, y + marker, 1, 1);
            }
        } else {
            display.text(x, y, {label.data(), label.size()});
        }
        x += spacing;
    }
}

enum class OverviewSection : std::uint8_t { all, header, channel, footer };

// Show the raw trim position only when one active additive mixer carries it.
[[nodiscard]] constexpr int overview_trim_origin(const Diagnostics& state,
                                                 const std::uint8_t channel) noexcept {
    const auto& model = state.model();
    const auto& controls = state.prepared().controls;
    const auto& frame = state.evaluation().frame;
    int origin = -1;
    unsigned active_lines = 0;
    bool non_additive = false;
    for (const auto& mix : model.mixes) {
        if (mix.destination != channel) {
            continue;
        }
        if constexpr (features::tankmix) {
            if (!tank_mix_active(mix.role, frame)) {
                continue;
            }
        }
        if (!coretx::detail::matches(mix.condition, controls, frame.logical)) {
            continue;
        }
        ++active_lines;
        non_additive = non_additive || mix.multiplex != Multiplex::add;
        if (!mix.carry_trim || mix.weight_percent.value() == 0) {
            continue;
        }
        const auto stick = coretx::detail::source_trim(mix.source, frame);
        if (stick == 0) {
            continue;
        }
        if (origin >= 0) {
            return -1;
        }
        origin = (stick < 0 ? -stick : stick) - 1;
    }
    if ((origin < 0) || ((active_lines > 1) && non_additive)) {
        return -1;
    }
    const auto physical = state.setup().mapping[static_cast<std::size_t>(origin)].physical_index;
    if ((physical < trim_count) && ((model.trim_switches & (1U << physical)) != 0)) {
        return -1;
    }
    return origin;
}

constexpr void render_overview_trim(const Diagnostics& state, coretx::ui::Framebuffer& display,
                                    const std::uint8_t channel, const int x) noexcept {
    using Layout = OverviewLayout;
    if (const auto origin = overview_trim_origin(state, channel); origin >= 0) {
        const auto trim = state.prepared().controls.trims[static_cast<std::size_t>(origin)].value();
        constexpr int trim_max = TrimSteps::maximum;
        const auto offset = (static_cast<int>(trim) * Layout::maximum_fill_height +
                             (trim < 0 ? -trim_max / 2 : trim_max / 2)) / trim_max;
        const auto y = Layout::zero_y - offset;
        display.rectangle(x + Layout::zero_left, y, Layout::zero_padding, 1);
        display.rectangle(x + Layout::bar_right + 1, y, Layout::zero_padding, 1);
    }
}

template <std::size_t Capacity>
constexpr void render_overview_header(coretx::ui::Framebuffer& display,
                                      const telemetry::FixedPool<Capacity>& pool,
                                      const RadioOutput output, const TimestampUs now,
                                      const std::string_view model_name,
                                      const RxVoltageSource rx_source = RxVoltageSource::automatic,
                                      const std::uint8_t rx_instance = 0,
                                      const std::size_t crsf_links = 1,
                                      const std::span<const RxVoltageSelection> auxiliary = {},
                                      const unsigned enabled_links = 0xFFU,
                                      const ArmingIndicator arming = ArmingIndicator::hidden) noexcept {
    using Layout = OverviewLayout;
    const auto links = std::min(crsf_links, telemetry::crsf_link_limit);
    if (output == RadioOutput::external && (features::x9e || links > 1)) {
        constexpr std::size_t visible = coretx::ui::Framebuffer::width >= 212 ? 3 : 1;
        const auto shown_links = [&] {
            if constexpr (features::x9e) {
                return static_cast<std::size_t>(std::popcount(
                    enabled_links & ((1U << std::min(links, std::size_t{8})) - 1U)));
            }
            return links;
        }();
        const auto pages = (shown_links + visible - 1) / visible;
        const std::size_t first = pages ? ((now.count() / 5'000'000U) % pages) * visible : 0;
        display.text(0, Layout::voltage_y, "TX");
        overview_voltage(pool, telemetry::transmitter_battery, display, 48, now);
        for (std::size_t i{}, ordinal{}; i < links && ordinal < first + visible; ++i) {
            if constexpr (features::x9e) {
                if (i >= 8 || !(enabled_links & (1U << i))) continue;
            }
            if (ordinal++ < first) continue;
            const auto slot = ordinal - 1 - first;
            const auto source = telemetry::crsf_source(static_cast<std::uint8_t>(i));
            const auto left = 53 * static_cast<int>(slot + 1);
            const auto selection = i > 0 && i <= auxiliary.size() ? auxiliary[i - 1]
                                            : RxVoltageSelection{rx_source, rx_instance};
            if constexpr (visible > 1) {
                const auto prefix = selection.source == RxVoltageSource::cells_minimum
                                        ? std::string_view{"MIN@"} : std::string_view{"RX@"};
                display.text(left, Layout::voltage_y, prefix);
                display.number(left + (static_cast<int>(prefix.size()) + 1) * Layout::character_width,
                               Layout::voltage_y, static_cast<int>(i + 1));
            } else {
                display.text(left, Layout::voltage_y, "M");
                display.number(left + 18, Layout::voltage_y, static_cast<int>(i + 1));
            }
            overview_voltage(pool, {source, crsf_voltage_quantity(selection.source), selection.instance},
                             display, left + 48, now, selection.source == RxVoltageSource::automatic);

            constexpr int signal_y = Layout::channel_heading_y;
            const auto signal_x = features::x9e
                ? Layout::link_stats_left + Layout::link_stats_spacing * static_cast<int>(slot)
                : 30 + 44 * static_cast<int>(slot);
            if constexpr (features::x9e) {
                display.text(signal_x, signal_y, "M");
                display.number(signal_x + 8, signal_y, static_cast<int>(i + 1));
                display.text(signal_x + 8, signal_y, ":");
            } else {
                display.number(signal_x + 6, signal_y, static_cast<int>(i + 1));
                display.text(signal_x + 6, signal_y, ":");
            }
            const auto* quality = pool.find({source, telemetry::Quantity::link_quality});
            const auto* rssi = pool.find({source, telemetry::Quantity::rssi, 1});
            if (quality && quality->fresh(now)) {
                display.number(signal_x + 24, signal_y, quality->value);
            } else {
                display.text(signal_x + 12, signal_y, "--");
            }
            display.text(signal_x + (features::x9e ? 24 : 26), signal_y, "/");
            if (rssi && rssi->fresh(now)) {
                display.number(signal_x + (features::x9e ? Layout::link_stats_width : 42),
                               signal_y, rssi->value);
            } else {
                display.text(signal_x + (features::x9e ? 36 : 28), signal_y, "--");
            }
        }
        const auto name = model_name.substr(0, Layout::model_name_characters);
        const int name_x = coretx::ui::Framebuffer::width -
                           static_cast<int>(name.size()) * Layout::character_width;
        int name_y = Layout::model_y;
        if constexpr (features::x9e) {
            if (shown_links) {
                display.text(Layout::left, Layout::channel_heading_y, "LQ/RSSI");
                const auto last_slot = static_cast<int>(std::min(shown_links - first, visible) - 1);
                const int stats_end = Layout::link_stats_left + last_slot * Layout::link_stats_spacing +
                                      Layout::link_stats_width;
                if (name_x < stats_end + Layout::character_width) name_y = Layout::model_overflow_y;
            }
        } else {
            display.text(Layout::left, Layout::channel_heading_y, "CH");
        }
        if (arming != ArmingIndicator::hidden) {
            render_channel_heading(display, Layout::model_overflow_y, arming);
        }
        display.text(name_x, name_y, name);
        return;
    }
    display.text(Layout::left, Layout::voltage_y, "TX");
    overview_voltage(pool, telemetry::transmitter_battery, display, Layout::tx_voltage_right, now);
    const bool external = output == RadioOutput::external;
    const bool minimum = features::crsf_cells && external && rx_source == RxVoltageSource::cells_minimum;
    if constexpr (coretx::ui::Framebuffer::width >= 212) {
        display.text(Layout::rx_label_x, Layout::voltage_y,
                     external ? (minimum ? "MIN@1" : "RX@1") : "RX");
    } else {
        display.text(Layout::rx_label_x, Layout::voltage_y, minimum ? "MIN" : "RX");
    }
    const auto source = output == RadioOutput::internal   ? telemetry::Source::afhds2a
                        : output == RadioOutput::external ? telemetry::Source::crsf
                                                          : telemetry::Source::local;
    if (output == RadioOutput::off) {
        display.text(Layout::rx_voltage_right - Layout::unavailable_width, Layout::voltage_y,
                     "--");
    } else {
        // The compact sender filters the selected Battery Sensor in its CRSF decoder.
        const bool automatic = features::minimal_sender_ui || !external ||
                               rx_source == RxVoltageSource::automatic;
        overview_voltage(pool,
                         {source, external ? crsf_voltage_quantity(rx_source)
                                           : telemetry::Quantity::receiver_voltage,
                          automatic ? std::uint8_t{} : rx_instance},
                         display, Layout::rx_voltage_right, now, automatic);
    }
    const bool internal = output == RadioOutput::internal;
    const bool crsf_quality = features::minimal_sender_ui && output == RadioOutput::external;
    const bool quality = internal || crsf_quality;
    display.text(Layout::signal_label_x, Layout::voltage_y, quality ? "LQ" : "RSSI");
    const auto signal = output == RadioOutput::off ? nullptr
        : pool.find({source, internal ? telemetry::Quantity::receiver_error
                           : crsf_quality ? telemetry::Quantity::link_quality
                                          : telemetry::Quantity::rssi,
                     !quality && source == telemetry::Source::crsf ? std::uint8_t{1} : std::uint8_t{0}});
    if (!signal || !signal->fresh(now)) {
        display.text(Layout::right - Layout::unavailable_width, Layout::voltage_y, "--");
    } else if (quality) {
        display.number(Layout::percent_x, Layout::voltage_y, internal ? 100 - signal->value : signal->value);
        display.text(Layout::percent_x, Layout::voltage_y, "%");
    } else {
        display.number(Layout::right, Layout::voltage_y, signal->value);
    }
    if constexpr (!features::x9e) {
        render_channel_heading(display, Layout::channel_heading_y, arming);
    } else if (arming != ArmingIndicator::hidden) {
        render_channel_heading(display, Layout::model_overflow_y, arming);
    }
    const auto name = model_name.substr(0, Layout::model_name_characters);
    display.text(coretx::ui::Framebuffer::width -
                     static_cast<int>(name.size()) * Layout::character_width,
                 Layout::model_y, name);
}

template <std::size_t Capacity>
constexpr void render_overview(const Diagnostics& state, coretx::ui::Framebuffer& display,
                               const telemetry::FixedPool<Capacity>& pool, const RadioOutput output,
                               const TimestampUs now, const std::string_view model_name,
                               const char* const model_error,
                               const OverviewSection section = OverviewSection::all,
                               const std::size_t selected_slot = 0,
                               const std::size_t crsf_links = 1,
                               const ArmingIndicator arming = ArmingIndicator::hidden) noexcept {
    using Layout = OverviewLayout;
    display.compact();
    if ((section == OverviewSection::all) || (section == OverviewSection::header)) {
#if defined(CORETX_X9E) && CORETX_X9E
        const auto& setup = state.input_setup();
        const auto enabled_links = static_cast<unsigned>(setup.external_module) |
                                   (static_cast<unsigned>(setup.crsf2_enabled) << 1U) |
                                   (static_cast<unsigned>(setup.crsf3_enabled) << 2U);
#else
        constexpr unsigned enabled_links = 0xFFU;
#endif
        render_overview_header(display, pool, output, now, model_name, state.model().rx_voltage_source,
                               state.model().rx_voltage_instance, crsf_links,
                               state.model().auxiliary_rx_voltage(), enabled_links, arming);
    }
    if ((section == OverviewSection::all) || (section == OverviewSection::channel)) {
        if (model_error) {
            display.text(Layout::left, Layout::message_y, model_error);
        } else if (!state.calibrated()) {
            display.text(Layout::left, Layout::message_y, coretx::ui::tr::need_cal);
        } else if (!state.output_valid()) {
            display.text(Layout::left, Layout::message_y,
                         !state.valid()      ? coretx::ui::tr::wait_for_adc
                         : !state.prepared() ? coretx::ui::tr::control_error
                                             : error_message(state.evaluation().status.code));
        } else {
#ifdef CORETX_LEGACY_RADIO
            for (std::size_t slot{0}; slot < overview_channel_count; ++slot) {
                if ((section == OverviewSection::channel) && (slot != selected_slot)) {
                    continue;
                }
                const auto channel = state.model().dashboard_channels[slot];
#else
            const auto& channels = state.model().dashboard_channels;
            const auto first = section == OverviewSection::channel ? selected_slot : 0U;
            const auto end = section == OverviewSection::channel ? first + 1U : channels.size();
            for (auto slot = first; slot < end && slot < channels.size(); ++slot) {
                const auto channel = channels[slot];
#endif
                if (channel == 0) {
                    continue;
                }
                const auto x = static_cast<int>(slot) * Layout::channel_spacing;
                display.rectangle(x + Layout::bar_left, Layout::bar_top, Layout::bar_width,
                                  Layout::bar_height, false);
                display.rectangle(x + Layout::bar_left, Layout::bar_top, Layout::bar_width,
                                  Layout::border_width);
                display.rectangle(x + Layout::bar_left, Layout::bar_bottom, Layout::bar_width,
                                  Layout::border_width);
                display.rectangle(x + Layout::bar_left, Layout::bar_top, Layout::border_width,
                                  Layout::bar_height);
                display.rectangle(x + Layout::bar_right, Layout::bar_top, Layout::border_width,
                                  Layout::bar_height);
                display.rectangle(x + Layout::bar_left, Layout::zero_y, Layout::bar_width,
                                  Layout::border_width);
                render_overview_trim(state, display, channel - 1, x);
                const auto value = std::clamp(state.evaluation().frame.channels[channel - 1],
                                              std::int16_t{-resolution}, resolution);
                const int height =
                    ((value < 0 ? -static_cast<int>(value) : value) * Layout::maximum_fill_height) /
                    resolution;
                if (height != 0) {
                    display.rectangle(x + Layout::fill_left,
                                      value > 0 ? Layout::zero_y - height : Layout::negative_fill_y,
                                      Layout::fill_width, height);
                }
                display.number(x + Layout::bar_right, Layout::channel_label_y, channel);
            }
        }
    }
    if ((section == OverviewSection::all) || (section == OverviewSection::footer)) {
        const auto active =
            state.output_valid() ? state.prepared().controls.active_switches : state.switch_mask();
        render_physical_switches(display,
                                 state.output_valid() ? state.prepared().controls.switches
                                                      : state.raw().switches,
                                 active, state.valid() ? active : std::uint16_t{0});
        constexpr bool wide = coretx::ui::Framebuffer::width > 128;
        constexpr auto switch_count = wide ? overview_channel_count : legacy_logical_switch_count;
        constexpr auto spacing = wide ? Layout::channel_spacing : Layout::logical_switch_spacing;
        for (std::size_t i{0}; i < switch_count; ++i) {
            const auto bit = logical_bit(i);
            const auto logical = state.evaluation().frame.logical;
            const bool disabled =
                state.model().logical_switches[i].function == LogicalFunction::disabled;
            const std::array<char, 3> label{
                wide ? static_cast<char>('0' + (i + 1) / 10) : 'V',
                wide ? static_cast<char>('0' + (i + 1) % 10) : static_cast<char>('1' + i),
                disabled                                                    ? (wide ? '.' : '-')
                : !state.output_valid() || ((logical.available & bit) == 0) ? '?'
                : ((logical.active & bit) != 0)                             ? (wide ? '+' : '1')
                                                                            : (wide ? '-' : '0')};
            display.text(static_cast<int>(i) * spacing,
                         Layout::logical_switches_y, {label.data(), label.size()});
        }
    }
    display.compact(false);
}

class DashboardDrawProgress {
  public:
    constexpr void reset() noexcept { phase_ = 0; }
    [[nodiscard]] constexpr bool in_progress() const noexcept { return phase_ != 0; }

    constexpr void begin_band(coretx::ui::Framebuffer& display) const noexcept {
        display.clip_page(phase_);
    }
    [[nodiscard]] constexpr bool finish_band(coretx::ui::Framebuffer& display) noexcept {
        display.reset_clip();
        if (++phase_ != 8) {
            return false;
        }
        reset();
        return true;
    }

    // Draw one section per service pass so sampling and RF can run between sections.
    template <std::size_t Capacity, typename Clock>
    [[nodiscard]] constexpr bool draw_overview(
        const Diagnostics& diagnostics, coretx::ui::Framebuffer& display,
        const telemetry::FixedPool<Capacity>& telemetry, const RadioOutput output,
        const std::size_t active_model, const std::string_view model_name,
        const std::size_t crsf_links, Clock now,
        const ArmingIndicator arming = ArmingIndicator::hidden) noexcept {
        if (in_progress() && model_ != active_model) {
            reset();
        }
        model_ = static_cast<std::uint8_t>(active_model);
        if (!in_progress()) {
            display.clear();
            render_overview(diagnostics, display, telemetry, output, now(), model_name, nullptr,
                            OverviewSection::header, 0, crsf_links, arming);
            phase_ = 1;
            return false;
        }
        if (phase_ <= overview_channel_count) {
            constexpr auto bars_per_pass = features::x9e ? 2 : 1;
            for (int i = 0; i < bars_per_pass && phase_ <= overview_channel_count; ++i) {
                render_overview(diagnostics, display, telemetry, output, now(), model_name, nullptr,
                                OverviewSection::channel, phase_ - 1U);
                ++phase_;
            }
            return false;
        }
        render_overview(diagnostics, display, telemetry, output, now(), model_name, nullptr,
                        OverviewSection::footer);
        reset();
        return true;
    }

  private:
    std::uint8_t phase_{};
    std::uint8_t model_{};
};

template <typename ModelType>
constexpr void render_switch_labels(const ModelType& model, const Diagnostics& diagnostics,
                                    const std::size_t page, ui::Framebuffer& display) noexcept {
    display.compact();
    display.text(0, 0, ui::tr::menu_switch_labels);
    const auto first = page * switch_labels_per_page;
    constexpr auto width = ui::Framebuffer::width / (features::x9e ? 2 : 1);
    const SwitchLabelUsage usage{model, diagnostics};
    usage.visit([&](const auto index, const auto input, const auto position, const bool locked) {
        if (index < first || index >= first + switch_labels_per_page) return;
        const auto row = index - first;
        const int x = static_cast<int>(row / switch_label_rows) * width;
        const int y = 8 + static_cast<int>(row % switch_label_rows) * 7;
        ui::detail::ConditionLabelBuffer name{};
        const auto key = ui::detail::condition_label(
            {true, static_cast<std::uint8_t>(input), position}, name, switch_names);
        SwitchLabelUsage::Suffix suffix{};
        display.text(x, y, key);
        display.text(x + static_cast<int>(key.size()) * display.character_width(), y,
                     usage.suffix(model, input, position, suffix));
        const auto text = usage.display_text(model, input, position, locked);
        MultiSwitchLabel label{};
        const auto clipped = text.substr(0, label.size());
        std::ranges::transform(clipped, label.begin(), [](char ch) { return ch == '\0' ? ' ' : ch; });
        display.text(x + 42, y, text.empty() ? "-" : std::string_view{label.data(), clipped.size()});
    });
    display.compact(false);
}

template <std::size_t Capacity = telemetry::Pool::capacity>
constexpr void render_dashboard(const Diagnostics& state, const char* const adc_error,
                                coretx::ui::Framebuffer& display, const SystemInfo& system = {},
                                const telemetry::FixedPool<Capacity>& telemetry = {},
                                const RadioOutput output = RadioOutput::off,
                                const char* const input_error = nullptr, const TimestampUs now = {},
                                const std::string_view model_name = "DIAG",
                                const char* const model_error = nullptr,
                                const std::size_t crsf_links = 1,
                                const ArmingIndicator arming = ArmingIndicator::hidden) noexcept {
    using Layout = CalibrationLayout;
    display.clear();
    if constexpr (!features::minimal_sender_ui) {
        if ((state.phase() == CalibrationPhase::idle) && state.on_system_page()) {
            render_system(system, display);
            return;
        }
    }
    if (input_error) {
        display.text(MessageLayout::input_x, MessageLayout::title_y, coretx::ui::tr::input_error);
        display.text(MessageLayout::input_x, MessageLayout::detail_y, input_error);
        return;
    }
    if (adc_error) {
        display.text(MessageLayout::left, MessageLayout::title_y, coretx::ui::tr::adc_error);
        display.text(MessageLayout::left, MessageLayout::detail_y, adc_error);
        return;
    }
    if constexpr (features::switch_labels) {
        if (state.phase() == CalibrationPhase::idle && state.model().switch_labels_enabled() &&
            state.page() >= state.switch_label_start() && state.page() < state.base_dashboard_pages()) {
            render_switch_labels(state.model(), state,
                                 state.page() - state.switch_label_start(), display);
            return;
        }
    }
    if (!features::minimal_sender_ui && state.phase() == CalibrationPhase::center) {
        display.text(Layout::left, Layout::title_y, coretx::ui::tr::cal_center);
        display.text(Layout::left, Layout::instructions_y, coretx::ui::tr::sticks_to_mid);
        display.text(Layout::left, Layout::throttle_y, coretx::ui::tr::gas_also_mid);
        if constexpr (features::i6s) {
            if (state.calibration_error() == CalibrationError::no_sample) {
                display.text(Layout::left, Layout::capture_y, coretx::ui::tr::wait_for_adc);
            }
            display.compact();
            display.text(0, 55, "OK");
            display.text(72, 55, coretx::ui::tr::touch_cancel);
            display.compact(false);
        } else {
            display.text(Layout::left, Layout::capture_y,
                         state.calibration_error() == CalibrationError::no_sample
                             ? coretx::ui::tr::wait_for_adc
                             : coretx::ui::tr::ok_capture);
            display.text(Layout::left, Layout::cancel_y, coretx::ui::tr::cancel_back);
        }
        return;
    }
    if (!features::minimal_sender_ui && state.phase() == CalibrationPhase::range) {
        display.compact();
        if (state.calibration_error() == CalibrationError::range) {
            display.text(Layout::range_label_x, Layout::title_y, coretx::ui::tr::bad_range);
            display.text(Layout::range_axis_x, Layout::title_y, state.bad_axis_name());
        } else {
            display.text(Layout::range_label_x, Layout::title_y,
                         state.calibration_error() == CalibrationError::no_sample
                             ? coretx::ui::tr::wait_for_adc
                             : coretx::ui::tr::move_apply);
        }
        if (state.calibration_pages() > 1) {
            display.number(Layout::page_separator_x, Layout::title_y,
                           static_cast<std::int32_t>(
                               state.calibration_first() / Diagnostics::calibration_rows + 1));
            display.text(Layout::page_separator_x, Layout::title_y, "/");
            display.number(Layout::screen_right, Layout::title_y,
                           static_cast<std::int32_t>(state.calibration_pages()));
        }
        for (std::size_t i{0}; i < Diagnostics::calibration_rows; ++i) {
            const auto row = state.calibration_row(state.calibration_first() + i);
            if (!row) {
                break;
            }
#ifdef CORETX_LEGACY_RADIO
            const auto y = Layout::range_first_y + static_cast<int>(i) * Layout::range_row_spacing;
            display.text(Layout::range_label_x, y, row->name);
            display.number(Layout::sample_right, y, row->sample);
            display.number(Layout::minimum_right, y, row->range.minimum);
            display.number(Layout::maximum_right, y, row->range.maximum);
#else
            const auto line = static_cast<int>(i);
            const bool second_column = features::x9e && line >= Layout::first_column_rows;
            const auto column = second_column ? Layout::range_width : 0;
            const auto column_row = second_column ? line - Layout::first_column_rows : line;
            const auto y = Layout::range_first_y + column_row * Layout::range_row_spacing;
            display.text(column + Layout::range_label_x, y, row->name);
            display.number(column + Layout::sample_right, y, row->sample);
            display.number(column + Layout::minimum_right, y, row->range.minimum);
            display.number(column + Layout::maximum_right, y, row->range.maximum);
#endif
        }
        display.compact(false);
        return;
    }
    if constexpr (features::minimal_sender_ui) {
        namespace tr = coretx::ui::tr;
        using Overview = OverviewLayout;
        display.compact();
        render_overview_header(display, telemetry, output, now, model_name,
                               state.model().rx_voltage_source, state.model().rx_voltage_instance,
                               crsf_links, {}, 0xFFU, arming);
        if (system.watchdog_resets != 0) {
            display.text(68, Overview::model_y, "W");
        }
        if (output == RadioOutput::off) {
            display.text(94, Overview::switches_y, "RF");
            display.text(106, Overview::switches_y, tr::radio_off);
        } else {
            display.text(94, Overview::switches_y, output == RadioOutput::internal ? "AFHDS2A" : "CRSF");
        }
        const auto message =
            model_error         ? model_error
            : !state.calibrated() ? tr::need_cal
            : !state.valid()      ? tr::wait_for_adc
            : !state.prepared()   ? tr::control_error
            : !state.output_valid() ? error_message(state.evaluation().status.code)
                                    : nullptr;
        if (message) {
            display.text(0, 32, message);
        } else {
            const auto& frame = state.evaluation().frame;
            for (std::size_t slot{0}; slot < overview_channel_count; ++slot) {
                const auto channel = state.model().dashboard_channels[slot];
                if (channel == 0) {
                    continue;
                }
                constexpr int top = Overview::bar_top, middle = Overview::zero_y,
                              bottom = Overview::bar_bottom, max_fill = Overview::maximum_fill_height;
                const int x = static_cast<int>(slot) * Overview::channel_spacing;
                display.rectangle(x + 4, top, 8, 1);
                display.rectangle(x + 4, middle, 8, 1);
                display.rectangle(x + 4, bottom, 8, 1);
                display.rectangle(x + 4, top, 1, bottom - top);
                display.rectangle(x + 11, top, 1, bottom - top);
                const int fill = std::clamp(static_cast<int>(frame.channels[channel - 1]) /
                                                (resolution / max_fill),
                                            -max_fill, max_fill);
                display.rectangle(x + 6, fill > 0 ? middle - fill : middle + 1, 4,
                                  fill < 0 ? -fill : fill);
                render_overview_trim(state, display, channel - 1, x);
                display.number(x + 12, Overview::channel_label_y, channel);
            }
            char switches[] = "A- B- C- D-";
            for (std::size_t i{0}; i < 4; ++i) {
                const auto position = state.raw().switches[i];
                switches[1 + i * 3] = position == SwitchPosition::up ? '^'
                                    : position == SwitchPosition::down ? 'v' : '-';
            }
            display.text(0, Overview::switches_y, {switches, sizeof(switches) - 1});
            const auto logical = frame.logical;
            for (std::size_t i{0}; i < legacy_logical_switch_count; ++i) {
                const auto bit = logical_bit(i);
                const std::array<char, 3> label{'V', static_cast<char>('1' + i),
                    state.model().logical_switches[i].function == LogicalFunction::disabled ? '-'
                    : !(logical.available & bit) ? '?' : (logical.active & bit) ? '1' : '0'};
                display.text(static_cast<int>(i) * Overview::logical_switch_spacing,
                             Overview::logical_switches_y, {label.data(), label.size()});
            }
        }
        display.compact(false);
    } else {
        render_overview(state, display, telemetry, output, now, model_name, model_error,
                        OverviewSection::all, 0, crsf_links, arming);
    }
}

} // namespace coretx::firmware
