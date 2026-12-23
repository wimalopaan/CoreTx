// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/crsf_client.hpp"
#include "boards/common/crsf_compact_menu.hpp"
#include "boards/common/crsf_link.hpp"
#include "boards/common/crsf_menu.hpp"
#if CORETX_ELRS_BIND_MANAGER
#include "boards/common/elrs_bind_dashboard.hpp"
#endif
#include "boards/common/multi_crsf_menu.hpp"
#include "platform/web/crsf_input_help.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {
namespace c = coretx::crsf;
namespace cfg = c::config;
using Bytes = std::vector<std::uint8_t>;

void require(const bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "CRSF config: %s\n", message);
        std::exit(EXIT_FAILURE);
    }
}
void string(Bytes& bytes, const char* text) {
    do {
        bytes.push_back(static_cast<std::uint8_t>(*text));
    } while (*text++ != '\0');
}
Bytes folder(const std::uint8_t parent, const Bytes& children) {
    Bytes bytes{parent, c::CRSF_FOLDER};
    string(bytes, "Folder");
    bytes.insert(bytes.end(), children.begin(), children.end());
    bytes.push_back(255);
    return bytes;
}
Bytes number(const std::uint8_t parent, const std::uint8_t value = 12) {
    Bytes bytes{parent, c::CRSF_UINT8};
    string(bytes, "Value");
    bytes.insert(bytes.end(), {value, 0, 100, 0, 0});
    return bytes;
}
Bytes command(const std::uint8_t status) {
    Bytes bytes{0, c::CRSF_COMMAND};
    string(bytes, "Bind");
    bytes.insert(bytes.end(), {status, 1});
    string(bytes, "Status");
    return bytes;
}
template <typename Client> struct ClientLink {
    Client client{};
    c::Telemetry telemetry{};
    cfg::Frame outbound{};
    std::uint32_t clock{};

    void reply(const std::uint8_t type, const Bytes& data,
               const std::uint8_t origin = c::CRSF_ADDRESS_CRSF_TRANSMITTER) {
        require(data.size() <= 58, "fixture frame fits wire limit");
        Bytes frame{c::CRSF_ADDRESS_BROADCAST, static_cast<std::uint8_t>(data.size() + 4), type,
                    c::CRSF_ADDRESS_RADIO_TRANSMITTER, origin};
        frame.insert(frame.end(), data.begin(), data.end());
        frame.push_back(c::crc8(std::span{frame}.subspan(2)));
        for (const auto byte : frame) {
            telemetry.push(byte, coretx::TimestampUs{clock}, client);
        }
        ++clock;
    }
    void entry(const std::uint8_t id, const Bytes& bytes) {
        std::size_t offset{};
        std::uint8_t chunk{};
        do {
            const auto count = std::min<std::size_t>(56, bytes.size() - offset);
            const auto remaining = (bytes.size() - offset - count + 55) / 56;
            Bytes data{id, static_cast<std::uint8_t>(remaining)};
            data.insert(data.end(), bytes.begin() + static_cast<std::ptrdiff_t>(offset),
                        bytes.begin() + static_cast<std::ptrdiff_t>(offset + count));
            reply(c::CRSF_FRAMETYPE_PARAMETER_SETTINGS_ENTRY, data);
            offset += count;
            if (remaining != 0) {
                request(id, ++chunk);
            }
        } while (offset < bytes.size());
    }
    void request(const std::uint8_t id, const std::uint8_t chunk = 0) {
        require(client.next_frame(coretx::TimestampUs{clock}, outbound) == 8, "read frame size");
        require((outbound[2] == c::CRSF_FRAMETYPE_PARAMETER_READ) && (outbound[5] == id) &&
                    (outbound[6] == chunk),
                "requested id/chunk");
        require(c::crc8(std::span{outbound}.subspan(2, 5)) == outbound[7], "request CRC");
    }
    void start(const std::uint8_t count) {
        client.open(coretx::TimestampUs{clock});
        require(client.next_frame(coretx::TimestampUs{clock}, outbound) == 6, "broadcast ping");
        require((outbound[3] == 0) && (outbound[4] == 0xEA), "ping routing");
        Bytes info{};
        string(info, "Module");
        info.resize(info.size() + 14);
        info[info.size() - 2] = count;
        reply(c::CRSF_FRAMETYPE_DEVICE_INFO, info);
        require(client.device_count() == 1, "device discovered via shared framing");
        client.select(0);
        request(0);
    }
};
using Link = ClientLink<coretx::firmware::CrsfClient>;

void compact_device_list() {
    using coretx::firmware::Key;
    ClientLink<cfg::CompactClient> link{};
    coretx::firmware::CompactCrsfMenu menu{};
    coretx::ui::Framebuffer display{};
    const auto now = [&] { return coretx::TimestampUs{link.clock}; };
    menu.open(link.client, now());
    constexpr std::array<std::uint8_t, 4> addresses{0xEE, 0xEC, 0xED, 0xE8};
    for (const auto address : addresses) {
        Bytes info{};
        string(info, "Module");
        info.resize(info.size() + 14);
        link.reply(c::CRSF_FRAMETYPE_DEVICE_INFO, info, address);
    }
    menu.render(link.client, display, now());
    require(display.pixel_at(127, 12) && !display.pixel_at(127, 42),
            "first device is initially highlighted");
    const auto name_drawn = [&](int y) {
        for (int x = 1; x < 37; ++x) {
            if (display.pixel_at(x, y)) {
                return true;
            }
        }
        return false;
    };
    require(name_drawn(22) && name_drawn(32) && name_drawn(42),
            "unselected devices are visible together");
    for (std::size_t i = 1; i < addresses.size(); ++i) {
        menu.handle(Key::down, link.client, now());
    }
    menu.render(link.client, display, now());
    require(!display.pixel_at(127, 12) && display.pixel_at(127, 42),
            "highlight follows the selected device");
    menu.handle(Key::ok, link.client, now());
    link.request(0);
    require(link.outbound[3] == addresses.back(), "OK opens the highlighted device");
}

void compact_folders_and_command() {
    using coretx::firmware::Key;
    ClientLink<cfg::CompactClient> link{};
    coretx::firmware::CompactCrsfMenu menu{};
    const auto key = [&](Key value) {
        menu.handle(value, link.client, coretx::TimestampUs{link.clock});
    };
    const auto action = [&](std::uint8_t value) {
        require(link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound) == 8 &&
                    link.outbound[2] == c::CRSF_FRAMETYPE_PARAMETER_WRITE &&
                    link.outbound[5] == 254 && link.outbound[6] == value,
                "compact client sends the requested command action");
    };
    menu.open(link.client, coretx::TimestampUs{link.clock});
    require(link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound) == 6 &&
                link.outbound[2] == c::CRSF_FRAMETYPE_DEVICE_PING && link.outbound[3] == 0,
            "compact client broadcasts device discovery");
    Bytes info{};
    string(info, "Module");
    info.resize(info.size() + 14);
    info[info.size() - 2] = 255;
    link.reply(c::CRSF_FRAMETYPE_DEVICE_INFO, info);
    require(link.client.device_count() == 1 && link.client.device_name(0) == "Module",
            "compact client discovers device via telemetry");
    key(Key::ok);
    link.request(0);
    link.entry(0, folder(0, {}));
    link.request(255);
    link.entry(255, folder(0, {254}));
    key(Key::ok);
    link.request(255);
    link.entry(255, folder(0, {254}));
    link.request(254);
    auto cmd = command(0);
    cmd[0] = 255;
    link.entry(254, cmd);
    key(Key::ok);
    require(link.client.next_frame_size() == 0, "opening local command confirmation does not send");
    key(Key::cancel);
    require(link.client.next_frame_size() == 0, "cancelling local confirmation does not send");
    key(Key::ok);
    key(Key::ok);
    action(1);
    cmd = command(3);
    cmd[0] = 255;
    cmd.pop_back();
    cmd.insert(cmd.end(), 90, 'X');
    cmd.push_back(0);
    link.entry(254, cmd);
    require(link.client.parameter()->text.size() == 96 &&
                link.client.command() == cfg::Command::confirmation &&
                link.client.next_frame_size() == 0,
            "chunked command status waits for a second, protocol-level confirmation");
    key(Key::ok);
    action(4);
    cmd = command(0);
    cmd[0] = 255;
    link.entry(254, cmd);
    require(link.client.command() == cfg::Command::idle, "device reply completes command");
    key(Key::cancel);
    link.request(0);
}

void compact_parameter_rows() {
    using coretx::firmware::Key;
    ClientLink<cfg::CompactClient> link{};
    coretx::firmware::CompactCrsfMenu menu{};
    coretx::ui::Framebuffer display{};
    const auto now = [&] { return coretx::TimestampUs{link.clock}; };
    const auto key = [&](Key value) { menu.handle(value, link.client, now()); };
    const auto reply = [&](std::uint8_t id, std::uint8_t value, bool hidden = false) {
        link.request(id);
        auto data = number(0, value);
        if (hidden) {
            data[1] |= c::CRSF_FIELD_HIDDEN;
        }
        link.entry(id, data);
    };
    const auto row_value = [&](std::size_t row) {
        const auto& preview = link.client.rows()[row];
        return std::string_view{preview.value.data(), preview.value_size};
    };
    menu.open(link.client, now());
    Bytes info{};
    string(info, "Module");
    info.resize(info.size() + 14);
    info[info.size() - 2] = 6;
    link.reply(c::CRSF_FRAMETYPE_DEVICE_INFO, info);
    key(Key::ok);
    link.request(0);
    link.entry(0, folder(0, {1, 2, 3, 4, 5, 6}));
    reply(1, 11);
    reply(2, 12, true);
    reply(3, 13);
    reply(4, 14);
    reply(5, 15);
    require(link.client.rows().size() == 4 && row_value(0) == "11" &&
                row_value(1) == "13" && row_value(2) == "14" && row_value(3) == "15",
            "four previews load without announcing hidden parameters");
    menu.render(link.client, display, now());
    require(display.pixel_at(0, 12) && display.pixel_at(126, 23) &&
                display.pixel_at(126, 33) && display.pixel_at(126, 43),
            "the selection and the other three right-aligned values are drawn together");
    key(Key::down);
    require(link.client.selected_row() == 1 && link.client.next_frame_size() == 0,
            "selection moves within the window without wire traffic");
    key(Key::ok);
    reply(3, 13);
    key(Key::none);
    key(Key::up);
    key(Key::ok);
    require(link.client.next_frame(now(), link.outbound) == 8 && link.outbound[5] == 3 &&
                link.outbound[6] == 14 &&
                link.outbound[2] == c::CRSF_FRAMETYPE_PARAMETER_WRITE,
            "editing reloads and writes the highlighted parameter, not the last prefetched one");
    link.entry(3, number(0, 14));
    require(row_value(1) == "14", "write verification updates the cached value");
    key(Key::down);
    key(Key::down);
    key(Key::down);
    reply(6, 16);
    require(link.client.selected_row() == 3 && row_value(0) == "14" && row_value(3) == "16",
            "scrolling down brings the next visible row into the window");
    for (unsigned i = 0; i < 4; ++i) {
        key(Key::up);
    }
    reply(2, 12, true);
    reply(1, 11);
    require(link.client.selected_row() == 0 && row_value(0) == "11" && row_value(3) == "15",
            "scrolling back preserves visible ordering and skips hidden rows");
}

void compact_lost_write_verification() {
    ClientLink<cfg::CompactClient> link{};
    link.start(1);
    link.entry(0, folder(0, {1}));
    link.request(1);
    link.entry(1, number(0));
    require(link.client.write(13), "compact client can edit a numeric parameter");
    const auto write = [&] {
        require(link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound) == 8 &&
                    link.outbound[2] == c::CRSF_FRAMETYPE_PARAMETER_WRITE &&
                    link.outbound[5] == 1 && link.outbound[6] == 13,
                "compact client sends a prepared write");
    };
    write();
    link.client.defer_frame();
    write();
    link.client.reset_stream();
    require(link.client.next_frame_size() == 0, "resetting the stream cannot repeat a write");
    link.clock += 500'000;
    link.client.service(coretx::TimestampUs{link.clock});
    link.request(1);
    link.entry(1, number(0, 12));
    require(!link.client.pending_write() && link.client.error() == cfg::Error::verification,
            "a lost acknowledgement triggers read-back, not a retry or false success");
}

void dashboard_discovery() {
    Link link{};
    link.client.open(coretx::TimestampUs{});
    require(link.client.next_frame(coretx::TimestampUs{}, link.outbound) == 6,
            "visible device dashboard starts discovery");
    link.client.suspend();
    link.client.service(coretx::TimestampUs{2'000'000});
    require(link.client.next_frame(coretx::TimestampUs{2'000'000}, link.outbound) == 0,
            "hidden device dashboard stops discovery");
    link.client.resume(coretx::TimestampUs{2'000'000});
    require(link.client.next_frame(coretx::TimestampUs{2'000'000}, link.outbound) == 6,
            "returning to device dashboard resumes discovery immediately");
    link.client.service(coretx::TimestampUs{3'000'000});
    require(link.client.next_frame(coretx::TimestampUs{3'000'000}, link.outbound) == 6,
            "device dashboard keeps pinging while visible");
}

void breadth_first_and_focus() {
    Link link{};
    link.start(8);
    link.entry(0, folder(0, {5, 1, 3}));
    require(link.client.count() == 3, "root lists children before they finish loading");
    require(!link.client.parameter(1), "unloaded row remains pending");
    link.request(5);
    link.entry(5, folder(0, {6, 2}));
    require(link.client.parameter(5).has_value(), "progressively cached first row");
    link.request(1);
    link.entry(1, number(0));
    link.request(3);
    link.entry(3, folder(0, {7}));
    link.request(6);
    link.entry(6, folder(5, {4}));
    link.request(2);
    link.entry(2, number(5));
    link.request(7);
    link.entry(7, number(3));
    link.request(4);
    link.entry(4, number(6));
    require(!link.client.busy(), "breadth-first traversal finishes");

    link.client.refresh();
    link.request(0);
    link.entry(0, folder(0, {5, 1, 3}));
    link.request(5);
    link.entry(5, folder(0, {6, 2}));
    link.request(1);
    link.entry(1, number(0));
    link.request(3);
    link.entry(3, folder(0, {7}));
    link.request(6);
    link.client.enter(3);
    link.request(7);
    link.entry(6, folder(5, {4}));
    require(!link.client.parameter(6), "late reply from preempted folder is ignored");
    link.entry(7, number(3));
    link.request(6);
    link.entry(6, folder(5, {4}));
    link.request(2);
    link.entry(2, number(5));
    link.request(4);
    link.entry(4, number(6));
    require(!link.client.busy(), "visible priority then background traversal finishes");

    link.client.enter(5);
    link.client.suspend();
    require((link.client.mode() == cfg::Mode::closed) &&
                (link.client.view_mode() == cfg::Mode::parameters) && (link.client.folder() == 5),
            "suspended dashboard retains its folder without scheduling requests");
    require(link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound) == 0,
            "hidden dashboard does not transmit");
    link.client.resume(coretx::TimestampUs{link.clock});
    require((link.client.folder() == 5) && !link.client.parameter(2) &&
                link.client.parameter(7).has_value(),
            "resume invalidates only displayed folder parameters");
    link.request(5);
    link.entry(5, folder(0, {6, 2}));
    link.request(6);
    link.entry(6, folder(5, {4}));
    link.request(2);
    link.entry(2, number(5, 25));
    require(!link.client.busy() && (link.client.parameter(2)->value == 25) &&
                link.client.parameter(4).has_value(),
            "folder refresh finishes without reloading nested or unrelated parameters");
}

void chunk_integrity_and_errors() {
    Link link{};
    link.start(40);
    const auto root = folder(0, {1, 2});
    Bytes first{0, 1};
    first.insert(first.end(), root.begin(), root.begin() + 5);
    link.reply(c::CRSF_FRAMETYPE_PARAMETER_SETTINGS_ENTRY, first);
    require(link.client.count() == 0, "partial folder is not published");
    link.request(0, 1);
    link.reply(c::CRSF_FRAMETYPE_PARAMETER_SETTINGS_ENTRY, first);
    require(link.client.next_frame_size() == 0, "duplicate chunk is not appended");
    Bytes last{0, 0};
    last.insert(last.end(), root.begin() + 5, root.end());
    link.reply(c::CRSF_FRAMETYPE_PARAMETER_SETTINGS_ENTRY, last);
    require(link.client.count() == 2, "folder published after final chunk");
    link.request(1);
    link.entry(1, {0, c::CRSF_STRING, 'N', 0, 'X'});
    require(link.client.error() == cfg::Error::malformed, "missing terminator rejected");
    link.request(2);
    auto oversized = number(0);
    oversized.resize(280, 42);
    link.entry(2, oversized);
    require(link.client.error() == cfg::Error::capacity, "oversized parameter visibly rejected");
    require(!link.client.busy(), "errors do not leave endless loading");

    Link cyclic{};
    cyclic.start(2);
    cyclic.entry(0, folder(0, {1}));
    cyclic.request(1);
    cyclic.entry(1, folder(0, {2}));
    cyclic.request(2);
    cyclic.entry(2, folder(1, {1}));
    require(cyclic.client.error() == cfg::Error::malformed, "cyclic folder rejected");
}

void parameter_error_identification() {
    namespace md = coretx::firmware::crsf_menu_detail;
    // 0xFF is reserved by CRSF, so the highest usable ID is 254.
    constexpr auto top = static_cast<std::uint8_t>(
        std::min<std::size_t>(254, coretx::firmware::CrsfClient::parameter_ids - 1));
    Link link{};
    link.start(2);
    link.entry(0, folder(0, {top, 2}));
    link.request(top);
    link.entry(top, {0, c::CRSF_STRING, 'N', 0, 'X'});
    link.request(2);
    link.entry(2, number(0));
    const auto footer_matches = [](const coretx::firmware::CrsfClient& client,
                                   const std::string& message) {
        coretx::firmware::CrsfMenu menu{};
        coretx::ui::Framebuffer display{};
        menu.render(client, display, coretx::TimestampUs{});
        coretx::ui::Framebuffer expected{};
        expected.small_text(0, md::help_y, message);
        for (int y{md::help_y}; y < coretx::ui::Framebuffer::height; ++y) {
            for (int x{0}; x < coretx::ui::Framebuffer::width; ++x) {
                if (display.pixel_at(x, y) != expected.pixel_at(x, y)) {
                    return false;
                }
            }
        }
        return true;
    };
    require(
        footer_matches(link.client, std::string{md::tr::crsf_invalid} + " #" + std::to_string(top)),
        "error footer retains the failed ID after another parameter finishes");
    Link root{};
    root.start(0);
    root.entry(0, number(0));
    require(footer_matches(root.client, std::string{md::tr::crsf_invalid} + " #0"),
            "root parameter zero has a visible error ID");
    link.client.open(coretx::TimestampUs{});
    link.reply(c::CRSF_FRAMETYPE_DEVICE_INFO, {'N'});
    require(footer_matches(link.client, md::tr::crsf_invalid),
            "device-information errors do not reuse a stale parameter ID");
}

void expanded_cache_retains_parameters() {
    static std::array<std::uint8_t, 65'536> pool{};
    using ExpandedClient = cfg::BasicClient<cfg::Limits{.cache_bytes = pool.size(), .cache_slots = 256},
                                             &pool>;
    ClientLink<ExpandedClient> link{};
    constexpr std::uint8_t count = 254; // 0 is the root; 255 is reserved.
    link.start(count);
    Bytes children{};
    for (std::uint8_t id{1}; id <= count; ++id) {
        children.push_back(id);
    }
    link.entry(0, folder(0, children));
    Bytes definition{0, c::CRSF_INFO};
    string(definition, "Info");
    definition.resize(ExpandedClient::maximum_parameter_bytes, 'x');
    definition.back() = 0;
    for (std::uint8_t id{1}; id <= count; ++id) {
        link.request(id);
        definition[definition.size() - 2] = id;
        link.entry(id, definition);
    }
    for (const auto first : {0U, 124U, 250U}) {
        link.client.window(first);
        require(link.client.next_frame_size() == 0, "expanded cache scrolls without refetching");
    }
    for (std::uint8_t id{1}; id <= count; ++id) {
        const auto entry = link.client.parameter(id);
        require(entry && entry->text.size() == definition.size() - 8 &&
                    static_cast<std::uint8_t>(entry->text.back()) == id,
                "expanded cache retains a maximum-size definition at every usable ID");
    }
    require(std::ranges::equal(std::span{pool}.subspan(count * definition.size(), definition.size()),
                               std::span{definition}),
            "expanded cache stores the raw definitions in the external pool");
}

void revisiting_device_menus() {
    using ExpandedClient = cfg::BasicClient<cfg::Limits{.cache_bytes = 65'536, .cache_slots = 256}>;
    ClientLink<ExpandedClient> link{};
    const auto tx = c::CRSF_ADDRESS_CRSF_TRANSMITTER;
    constexpr std::uint8_t rx = 0xec;
    const auto announce_receiver = [&](std::uint8_t serial) {
        Bytes info{};
        string(info, "ER6");
        info.resize(info.size() + 14);
        info[4] = serial;
        info[info.size() - 2] = 1;
        link.reply(c::CRSF_FRAMETYPE_DEVICE_INFO, info, rx);
    };
    const auto load = [&](std::uint8_t address, std::uint8_t value) {
        const auto send_entry = [&](const std::uint8_t id, const Bytes& definition) {
            Bytes data{id, 0};
            data.insert(data.end(), definition.begin(), definition.end());
            link.reply(c::CRSF_FRAMETYPE_PARAMETER_SETTINGS_ENTRY, data, address);
        };
        send_entry(0, folder(0, {1}));
        link.request(1);
        send_entry(1, number(0, value));
    };
    const auto cached = [&](const std::uint8_t value) {
        const auto parameter = link.client.parameter(1);
        require(parameter && parameter->value == value && link.client.next_frame_size() == 0,
                "reopening the same device shows its own cached settings without a request");
    };
    link.start(1);
    load(tx, 11);
    link.client.return_to_devices();
    announce_receiver(1);
    require(link.client.device_count() == 2, "returning keeps the discovered devices");
    link.client.select(0);
    cached(11);
    link.client.return_to_devices();
    link.client.select(1);
    link.request(0);
    load(rx, 22);
    link.client.return_to_devices();
    link.client.select(0);
    cached(11);
    link.client.return_to_devices();
    link.client.select(1);
    cached(22);
    link.client.return_to_devices();
    link.client.select(0);
    cached(11);
    link.client.return_to_devices();
    announce_receiver(2);
    link.client.select(1);
    require(!link.client.parameter(1), "different receiver at the same address invalidates cache");
    link.request(0);
}

void large_folder_cache_and_scroll() {
    constexpr auto count = static_cast<std::uint8_t>(
        std::min<std::size_t>(80, coretx::firmware::CrsfClient::parameter_ids - 1));
    Link link{};
    link.start(count);
    Bytes children{};
    for (std::uint8_t i{1}; i <= count; ++i) {
        children.push_back(i);
    }
    link.entry(0, folder(0, children));
    for (std::uint8_t i{1}; i <= count; ++i) {
        link.request(i);
        link.entry(i, number(0));
    }
    require(link.client.count() == count, "large folder tree is not cache-size limited");
    for (std::uint8_t i{1}; i <= 4; ++i) {
        require(link.client.parameter(i).has_value(), "visible rows remain pinned");
    }
    require(!link.client.parameter(30), "background entries may be evicted");
    link.client.window(29);
    for (std::uint8_t i{30}; i <= 33; ++i) {
        link.request(i);
        link.entry(i, number(0));
    }
    require(!link.client.busy(), "scrolling refills only missing visible rows");
    for (std::uint8_t i{30}; i <= 33; ++i) {
        require(link.client.parameter(i).has_value(), "new viewport pinned");
    }
    // 0xFF is reserved by CRSF, so the highest usable ID is 254.
    constexpr auto top = static_cast<std::uint8_t>(
        std::min<std::size_t>(254, coretx::firmware::CrsfClient::parameter_ids - 1));
    Link sparse{};
    sparse.start(1);
    sparse.entry(0, folder(0, {top}));
    sparse.request(top);
    sparse.entry(top, number(0));
    require(!sparse.client.busy(), "root child IDs, not advertised count, drive modern traversal");
    if constexpr (coretx::firmware::CrsfClient::parameter_ids < 256) {
        constexpr auto beyond =
            static_cast<std::uint8_t>(coretx::firmware::CrsfClient::parameter_ids);
        Link child{};
        child.start(1);
        child.entry(0, folder(0, {beyond}));
        require(child.client.error() == cfg::Error::capacity,
                "child IDs beyond the configured table size are rejected");
        Link legacy{};
        legacy.start(beyond);
        for (unsigned retry{0}; retry < 2; ++retry) {
            legacy.clock += 500'000;
            legacy.request(0);
        }
        legacy.clock += 500'000;
        (void)legacy.client.next_frame(coretx::TimestampUs{legacy.clock}, legacy.outbound);
        require(legacy.client.error() == cfg::Error::capacity,
                "legacy parameter counts beyond the table size are rejected");
    }
}

void write_verification_and_folder_refresh() {
    Link link{};
    link.start(2);
    link.entry(0, folder(0, {1, 2}));
    link.request(1);
    link.entry(1, number(0));
    link.request(2);
    link.entry(2, number(0));
    require(link.client.write(1, 23), "write accepted");
    require(link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound) == 8,
            "write frame");
    require((link.outbound[2] == 0x2D) && (link.outbound[5] == 1) && (link.outbound[6] == 23),
            "value wire encoding");
    link.reply(0x2D, {1, 23}, 0xEC);
    require(link.client.next_frame_size() == 0, "foreign-origin ACK ignored");
    link.reply(0x2D, {1, 23});
    require(!link.client.parameter(2), "entire folder invalidated, not just written entry");
    link.request(0);
    link.entry(0, folder(0, {2, 1}));
    link.request(2);
    link.entry(2, number(0));
    link.request(1);
    link.entry(1, number(0, 23));
    require(link.client.item(0) == 2, "new folder child order is used");
    require(link.client.write(1, 24), "second write accepted");
    (void)link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound);
    link.reply(0x2D, {1, 25});
    require(link.client.error() == cfg::Error::verification, "mismatched write ACK reported");
    link.request(0);
    link.entry(0, folder(0, {2, 1}));
    link.request(2);
    link.entry(2, number(0));
    link.request(1);
    link.entry(1, number(0, 25));

    require(link.client.write(1, 26), "retry after verification error");
    (void)link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound);
    link.entry(1, number(0, 26));
    link.request(0);
}

void deferred_write_verification_read() {
    Link link{};
    link.start(1);
    link.entry(0, folder(0, {1}));
    link.request(1);
    link.entry(1, number(0));
    require(link.client.write(1, 23), "queue value write");
    const auto request_write = [&] {
        require(link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound) == 8 &&
                    link.outbound[2] == c::CRSF_FRAMETYPE_PARAMETER_WRITE,
                "send value write");
    };
    request_write();
    link.client.defer_frame();
    request_write();
    link.clock += 500'000;
    link.request(1);
    link.client.defer_frame();
    link.request(1);
    link.entry(1, number(0, 23));
    require(!link.client.pending_write() && link.client.error() == cfg::Error::none,
            "deferred read verifies the value without resending the write");
}

void timeout_and_legacy() {
    for (const std::uint32_t initial : {0U, 0xFFF00000U}) {
        Link link{};
        link.clock = initial;
        link.start(2);
        for (unsigned retry{0}; retry < 2; ++retry) {
            link.clock += 500'000;
            link.request(0);
        }
        link.clock += 500'000;
        link.request(1);
        link.entry(1, number(0));
        link.request(2);
        link.entry(2, number(0));
        require(!link.client.busy() && (link.client.count() == 2),
                "legacy fallback and timer wrap");
        require(link.client.write(1, 50), "legacy write");
        (void)link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound);
        for (unsigned retry{0}; retry < 2; ++retry) {
            link.clock += 500'000;
            link.request(1);
        }
        link.clock += 500'000;
        link.client.service(coretx::TimestampUs{link.clock});
        require(link.client.error() == cfg::Error::timeout, "unacknowledged write fails");
    }
}

void remote_retries() {
    Link link{};
    link.client.open(coretx::TimestampUs{});
    require(link.client.next_frame(coretx::TimestampUs{}, link.outbound) == 6, "receiver ping");
    Bytes info{};
    string(info, "Receiver");
    info.resize(info.size() + 14);
    info[info.size() - 2] = 2;
    link.reply(c::CRSF_FRAMETYPE_DEVICE_INFO, info, c::CRSF_ADDRESS_CRSF_RECEIVER);
    link.client.select(0);
    link.request(0);
    const auto entry = [&](const std::uint8_t id, const Bytes& bytes) {
        Bytes data{id, 0};
        data.insert(data.end(), bytes.begin(), bytes.end());
        link.reply(c::CRSF_FRAMETYPE_PARAMETER_SETTINGS_ENTRY, data, c::CRSF_ADDRESS_CRSF_RECEIVER);
    };
    entry(0, folder(0, {1, 2}));
    link.request(1);
    // Replies over the RF link may take seconds; configured retries precede a missing-reply error.
    constexpr auto retries = coretx::firmware::tuning::crsf_remote_retries;
    constexpr auto timeout = coretx::firmware::tuning::crsf_remote_timeout_ms * 1'000U;
    for (unsigned retry{0}; retry < retries; ++retry) {
        link.clock += timeout - 1;
        require(link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound) == 0,
                "receiver reply is awaited for the remote timeout");
        link.clock += 1;
        link.request(1);
    }
    entry(1, number(0));
    require(link.client.error() == cfg::Error::none, "late receiver reply still loads");
    link.request(2);
    for (unsigned retry{0}; retry < retries; ++retry) {
        link.clock += timeout;
        link.request(2);
    }
    link.clock += timeout;
    link.client.service(coretx::TimestampUs{link.clock});
    require((link.client.error() == cfg::Error::timeout) && (link.client.error_parameter() == 2),
            "receiver parameter fails after all remote retries");

    // A write without acknowledgement is verified by reading the parameter back.
    require(link.client.write(1, 7), "receiver write");
    (void)link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound);
    require(link.outbound[2] == c::CRSF_FRAMETYPE_PARAMETER_WRITE, "receiver write frame");
    link.clock += timeout;
    link.request(1);
    link.clock += timeout;
    link.request(1);
    entry(1, number(0, 7));
    require(!link.client.pending_write() && (link.client.error() == cfg::Error::none),
            "late receiver write verified by read-back");
}

void fixed_point_and_command() {
    Bytes floating{0, c::CRSF_FLOAT};
    string(floating, "Frequency");
    const auto integer = [&](const std::int32_t value) {
        const auto raw = static_cast<std::uint32_t>(value);
        for (unsigned i{0}; i < 4; ++i) {
            floating.push_back(static_cast<std::uint8_t>(raw >> ((3U - i) * 8U)));
        }
    };
    integer(-125);
    integer(-200);
    integer(200);
    integer(0);
    floating.push_back(2);
    integer(5);
    string(floating, "MHz");
    const auto parsed = cfg::parse(floating);
    require(parsed && (parsed->value == -125) && (parsed->decimals == 2) && (parsed->step == 5),
            "FLOAT uses scaled integers, not floating point");
    floating.resize(floating.size() - 4);
    require(cfg::parse(floating).has_value(), "absent optional unit is allowed");
    floating.push_back('X');
    require(!cfg::parse(floating), "present but unterminated unit is rejected");
    auto status_only = command(2);
    status_only.resize(status_only.size() - 7);
    require(cfg::parse(status_only).has_value(), "command status without optional info");

    Link link{};
    link.start(1);
    link.entry(0, folder(0, {1}));
    link.request(1);
    link.entry(1, command(0));
    require(link.client.start_command(1), "command start");
    (void)link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound);
    require(link.outbound[6] == 1, "START status");
    link.entry(1, command(3));
    require(link.client.command() == cfg::Command::confirmation, "confirmation required");
    require(link.client.confirm_command(), "confirm command");
    (void)link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound);
    require(link.outbound[6] == 4, "CONFIRM status");
    link.entry(1, command(2));
    link.entry(1, command(2));
    require(link.client.command() == cfg::Command::running, "unsolicited progress is accepted");
    link.clock += 100'000;
    (void)link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound);
    require(link.outbound[6] == 6, "periodic POLL");
    link.entry(1, command(0));
    require(link.client.command() == cfg::Command::idle, "command complete");
    link.request(0);

    Link running{};
    running.start(1);
    running.entry(0, folder(0, {1}));
    running.request(1);
    running.entry(1, command(2));
    require(running.client.start_command(1, coretx::TimestampUs{running.clock}),
            "already running command adopted without a duplicate START");
    require(running.client.cancel_command(), "cancel running command");
    (void)running.client.next_frame(coretx::TimestampUs{running.clock}, running.outbound);
    require(running.outbound[6] == 5, "CANCEL status");
    running.entry(1, command(2));
    require(running.client.command() == cfg::Command::cancelling,
            "late progress does not undo requested cancellation");
    running.entry(1, command(0));
    running.request(0);
}

void string_write_and_disconnected_edit() {
    using coretx::firmware::Key;
    Link link{};
    coretx::firmware::CrsfMenu menu{};
    menu.open(link.client, coretx::TimestampUs{});
    link.start(1);
    link.entry(0, folder(0, {1}));
    link.request(1);
    Bytes text{0, c::CRSF_STRING};
    string(text, "Name");
    string(text, "A");
    text.push_back(20);
    link.entry(1, text);
    menu.handle(Key::ok, link.client, coretx::TimestampUs{});
    menu.handle(Key::up, link.client, coretx::TimestampUs{});
    menu.handle(Key::ok_long, link.client, coretx::TimestampUs{});
    require(link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound) == 9,
            "string write frame");
    require((link.outbound[6] == 'B') && (link.outbound[7] == 0), "string NUL terminator");
    link.reply(0x2D, {1, 'B', 0});
    link.request(0);
    link.entry(0, folder(0, {1}));
    link.request(1);
    link.entry(1, text);
    menu.handle(Key::ok, link.client, coretx::TimestampUs{});
    link.client.transport_lost();
    require(!link.client.write(1, "More than twenty characters") &&
                (link.client.error() == cfg::Error::link),
            "invalid writes cannot clear a transport failure");
    menu.handle(Key::ok_long, link.client, coretx::TimestampUs{});
    require((link.client.error() == cfg::Error::link) && !link.client.pending_write(),
            "lost link cannot be revived by confirming a stale edit");
    menu.handle(Key::cancel, link.client, coretx::TimestampUs{});
    require(!menu.visible(), "lost link remains escapable");
}

void web_text_input() {
    using coretx::firmware::Key;
    Link link{};
    coretx::firmware::CrsfMenu menu{};
    menu.open(link.client, coretx::TimestampUs{});
    link.start(1);
    link.entry(0, folder(0, {1}));
    link.request(1);
    Bytes text{0, c::CRSF_STRING};
    string(text, "Name");
    string(text, "A");
    text.push_back(20);
    link.entry(1, text);
    const auto field = menu.text_input(link.client);
    require(field.id != 0 && field.label == "Name" && field.value == "A" && field.limit == 20,
            "selected CRSF string exposes its native metadata without opening an edit");
    require(menu.submit_text("Not allowed!", link.client, {}) && !menu.editing() &&
                !link.client.pending_write(),
            "invalid characters do not begin an edit or a remote write");
    require(menu.submit_text(std::string(21, 'A'), link.client, {}),
            "remote string limit is enforced");
    const std::string value = "Abc-_.:/;01234567890";
    require(value.size() == 20 && !menu.submit_text(value, link.client, {}),
            "maximum-length CRSF string uses the existing write transaction");
    require(menu.text_input(link.client).id == 0, "pending writes have no input help");
    require(link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound) == 28 &&
                std::equal(value.begin(), value.end(), link.outbound.begin() + 6) &&
                link.outbound[26] == 0,
            "text submission transmits the complete value with NUL terminator");
    Bytes reply{1};
    reply.insert(reply.end(), value.begin(), value.end());
    reply.push_back(0);
    link.reply(0x2D, reply);
    link.request(0);
    link.entry(0, folder(0, {1}));
    link.request(1);
    link.entry(1, text);
    menu.handle(Key::ok, link.client, {});
    require(menu.text_input(link.client).value == "A", "open native text edit exposes its draft");
    link.client.transport_lost();
    require(menu.text_input(link.client).id == 0 &&
                menu.submit_text("Lost", link.client, {}) &&
                !link.client.pending_write() && link.client.error() == cfg::Error::link,
            "disconnected CRSF fields cannot be changed by web text input");
}

void web_value_input() {
    using coretx::firmware::Key;
    using coretx::ui::InputKind;
    {
        Link link{};
        coretx::firmware::CrsfMenu menu{};
        menu.open(link.client, {});
        link.start(1);
        link.entry(0, folder(0, {1}));
        link.request(1);
        link.entry(1, number(0));
        auto field = menu.value_input(link.client);
        require(field.kind == InputKind::number && field.value == 12 && field.minimum == 0 &&
                    field.maximum == 100 && field.step == 1,
                "CRSF numeric metadata comes from the remote parameter");
        require(menu.submit_value(101, link.client, {}) &&
                    !link.client.pending_write() && !menu.editing(),
                "invalid CRSF numeric values do not begin an edit");
        require(!menu.submit_value(99, link.client, {}) &&
                    menu.value_input(link.client).id == 0,
                "numeric submission waits for native remote verification");
        require(link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound) == 8 &&
                    link.outbound[6] == 99,
                "CRSF uint8 submission uses the native wire format");
    }
    {
        Link link{};
        coretx::firmware::CrsfMenu menu{};
        menu.open(link.client, {});
        link.start(1);
        link.entry(0, folder(0, {1}));
        link.request(1);
        Bytes selection{0, c::CRSF_TEXT_SELECTION};
        string(selection, "Mode");
        string(selection, "Low;Medium;High");
        selection.insert(selection.end(), {1, 1, 2, 1, 0});
        link.entry(1, selection);
        const auto field = menu.value_input(link.client);
        require(field.kind == InputKind::choice && field.options.size() == 2 &&
                    field.options[0].value == 1 && field.options[0].label == "Medium" &&
                    field.options[1].value == 2 && field.options[1].label == "High",
                "CRSF dropdown respects nonzero minimum and native option indices");
        require(menu.submit_value(0, link.client, {}),
                "unavailable CRSF options cannot be injected");
        require(!menu.submit_value(2, link.client, {}),
                "CRSF selection uses the existing write transaction");
    }
    {
        Link link{};
        coretx::firmware::CrsfMenu menu{};
        menu.open(link.client, {});
        link.start(1);
        link.entry(0, folder(0, {1}));
        link.request(1);
        Bytes floating{0, c::CRSF_FLOAT};
        string(floating, "Frequency");
        const auto integer = [&](const std::int32_t value) {
            const auto raw = static_cast<std::uint32_t>(value);
            for (unsigned i{0}; i < 4; ++i) {
                floating.push_back(static_cast<std::uint8_t>(raw >> ((3U - i) * 8U)));
            }
        };
        integer(-125);
        integer(-200);
        integer(200);
        integer(0);
        floating.push_back(2);
        integer(5);
        string(floating, "MHz");
        link.entry(1, floating);
        const auto field = menu.value_input(link.client);
        require(field.decimals == 2 && field.value == -125 && field.step == 5 &&
                    field.unit == "MHz",
                "fixed-point CRSF metadata preserves decimals, step and unit");
        require(menu.submit_value(126, link.client, {}),
                "fixed-point step is enforced before a remote write");
        menu.handle(Key::ok, link.client, {});
        require(!menu.submit_value(125, link.client, {}),
                "web assistance can confirm an already open native numeric edit");
        require(link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound) == 11 &&
                    link.outbound[6] == 0 && link.outbound[7] == 0 && link.outbound[8] == 0 &&
                    link.outbound[9] == 125,
                "fixed-point value is transmitted as a big-endian scaled integer");
    }
}

void whole_percent_parameters() {
    using coretx::firmware::Key;
    for (const bool native : {false, true}) {
        for (const bool changed : {false, true}) {
            Link link{};
            coretx::firmware::CrsfMenu menu{};
            menu.open(link.client, {});
            link.start(1);
            link.entry(0, folder(0, {1}));
            link.request(1);
            Bytes floating{0, c::CRSF_FLOAT};
            string(floating, "Gain");
            const auto integer = [&](const std::int32_t value) {
                const auto raw = static_cast<std::uint32_t>(value);
                for (unsigned i{0}; i < 4; ++i) {
                    floating.push_back(static_cast<std::uint8_t>(raw >> ((3U - i) * 8U)));
                }
            };
            integer(-125);
            integer(-200);
            integer(200);
            integer(0);
            floating.push_back(2);
            integer(5);
            string(floating, "%");
            link.entry(1, floating);
            const auto field = menu.value_input(link.client);
            require(field.unit == "%" && field.decimals == 0 && field.step == 1 &&
                        field.value == -1 && field.minimum == -2 && field.maximum == 2,
                    "CRSF percent parameters expose whole percentages, not scaled decimals");
            require(menu.submit_value(3, link.client, {}) &&
                        !link.client.pending_write(),
                    "Whole-percent CRSF bounds are enforced before sending");
            if (native) {
                menu.handle(Key::ok, link.client, {});
                if (changed) {
                    menu.handle(Key::down, link.client, {});
                }
                menu.handle(Key::ok, link.client, {});
            } else {
                require(!menu.submit_value(changed ? -2 : -1, link.client, {}),
                        "Whole-percent web CRSF edits use native confirmation");
            }
            require(link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound) == 11,
                    "Percent parameters retain the CRSF float wire format");
            std::uint32_t transmitted{};
            for (std::size_t i{6}; i < 10; ++i) {
                transmitted = (transmitted << 8) | link.outbound[i];
            }
            require(transmitted == static_cast<std::uint32_t>(changed ? -200 : -125),
                    "Unchanged CRSF fractions survive confirmation; edits use whole percents");
        }
    }
}

void root_uses_selected_device_name() {
    Link link{};
    coretx::firmware::CrsfMenu menu{};
    menu.open(link.client, coretx::TimestampUs{});
    coretx::ui::Framebuffer expected{};
    expected.text(0, 0, coretx::ui::tr::crsf_devices);
    const auto title_matches = [&] {
        coretx::ui::Framebuffer display{};
        menu.render(link.client, display, coretx::TimestampUs{});
        for (int y{0}; y < display.character_height(); ++y) {
            for (int x{0}; x < 122; ++x) {
                if (display.pixel_at(x, y) != expected.pixel_at(x, y)) {
                    return false;
                }
            }
        }
        return true;
    };
    require(title_matches(), "discovery header names CRSF devices");
    (void)link.client.next_frame(coretx::TimestampUs{}, link.outbound);
    for (const auto address : {c::CRSF_ADDRESS_CRSF_TRANSMITTER, c::CRSF_ADDRESS_CRSF_RECEIVER}) {
        Bytes info{};
        string(info, address == c::CRSF_ADDRESS_CRSF_TRANSMITTER ? "Module" : "Receiver");
        info.resize(info.size() + 14);
        link.reply(c::CRSF_FRAMETYPE_DEVICE_INFO, info, address);
    }
    link.client.select(1);
    expected.clear();
    expected.text(0, 0, "Receiver");
    require(title_matches(), "selected device name appears before the root definition arrives");
    link.request(0);
    Bytes data{0, 0};
    const auto root = folder(0, {});
    data.insert(data.end(), root.begin(), root.end());
    link.reply(c::CRSF_FRAMETYPE_PARAMETER_SETTINGS_ENTRY, data, c::CRSF_ADDRESS_CRSF_RECEIVER);
    require(title_matches(), "root wire name cannot replace the selected device-info name");
}

void menu_titles_and_value_details() {
    using coretx::firmware::Key;
    namespace md = coretx::firmware::crsf_menu_detail;
    Link link{};
    coretx::firmware::CrsfMenu menu{};
    menu.open(link.client, coretx::TimestampUs{});
    link.start(6);
    link.entry(0, folder(0, {1, 2, 3, 6}));
    link.request(1);
    Bytes selection{0, c::CRSF_TEXT_SELECTION};
    string(selection, "Mode");
    string(selection, "Low;High");
    selection.insert(selection.end(), {1, 0, 1, 0, 0});
    link.entry(1, selection);
    link.request(2);
    Bytes text{0, c::CRSF_STRING};
    string(text, "Name");
    string(text, "ABCDEFGHIJKLMN");
    text.push_back(20);
    link.entry(2, text);
    link.request(3);
    link.entry(3, folder(0, {4, 5}));
    link.request(6);
    Bytes info{0, c::CRSF_INFO};
    string(info, "Version");
    string(info, "Firmware");
    link.entry(6, info);
    link.request(4);
    auto status = command(0);
    status[0] = 3;
    link.entry(4, status);
    link.request(5);
    auto numeric = number(3);
    numeric.pop_back();
    string(numeric, "Hz");
    link.entry(5, numeric);

    coretx::ui::Framebuffer display{};
    const auto matches = [&](const coretx::ui::Framebuffer& expected, const int top,
                             const int bottom, const int left = 0, const int right = 128) {
        for (int y{top}; y < bottom; ++y) {
            for (int x{left}; x < right; ++x) {
                if (display.pixel_at(x, y) != expected.pixel_at(x, y)) {
                    return false;
                }
            }
        }
        return true;
    };
    menu.render(link.client, display, coretx::TimestampUs{});
    coretx::ui::Framebuffer expected{};
    expected.text(0, md::header_y, "Module");
    require(matches(expected, 0, 8, 0, 122), "root wire name is replaced by the device-info name");
    constexpr int unused_y = md::list_y + cfg::visible_rows * md::row_height;
    const auto value_matches = [&](const std::string_view value, const std::size_t row,
                                   const bool selected,
                                   const std::size_t cursor = md::value_columns) {
        expected.clear();
        const int y = md::list_y + static_cast<int>(row) * md::row_height;
        if (selected) {
            expected.rectangle(0, y - 1, 128, md::row_height);
        }
        const int x = md::value_right - static_cast<int>(value.size()) * md::value_character_width;
        expected.small_text(x, y + 2, value, !selected);
        if (cursor < md::value_columns) {
            expected.rectangle(x + static_cast<int>(cursor) * md::value_character_width,
                               y + md::row_height - 2, 3, 1, !selected);
        }
        return matches(expected, y + 2, y + md::row_height - 1,
                       md::value_right - md::value_columns * md::value_character_width);
    };
    expected.clear();
    require(matches(expected, unused_y, md::help_y), "selection has no second footer");
    require(value_matches("High", 0, true), "selection value is right aligned");
    require(value_matches(">", 2, false), "folder indicator is right aligned");
    require(value_matches("Firmware", 3, false), "info text is right aligned");

    menu.handle(Key::down, link.client, coretx::TimestampUs{});
    menu.render(link.client, display, coretx::TimestampUs{});
    expected.clear();
    require(matches(expected, unused_y, md::help_y), "string has no second footer");
    require(value_matches("ABCDEFGHIJKLM", 1, true), "long string fits the right-aligned field");
    menu.handle(Key::ok, link.client, coretx::TimestampUs{});
    menu.render(link.client, display, coretx::TimestampUs{});
    require(value_matches("ABCDEFGHIJKLM", 1, true, 0), "string cursor is in its value row");
    for (std::size_t i{0}; i < md::value_columns; ++i) {
        menu.handle(Key::ok, link.client, coretx::TimestampUs{});
    }
    menu.render(link.client, display, coretx::TimestampUs{});
    require(value_matches("N", 1, true, 0), "string window follows the cursor beyond its width");
    menu.handle(Key::ok, link.client, coretx::TimestampUs{});
    menu.render(link.client, display, coretx::TimestampUs{});
    require(value_matches("N ", 1, true, 1), "string end cursor stays inside the value field");
    expected.clear();
    require(matches(expected, unused_y, md::help_y), "string editor has no second footer");
    menu.handle(Key::cancel, link.client, coretx::TimestampUs{});
    menu.handle(Key::down, link.client, coretx::TimestampUs{});
    menu.handle(Key::down, link.client, coretx::TimestampUs{});
    menu.render(link.client, display, coretx::TimestampUs{});
    expected.clear();
    require(matches(expected, unused_y, md::help_y), "selected info has no second footer");
    menu.handle(Key::up, link.client, coretx::TimestampUs{});
    menu.handle(Key::ok, link.client, coretx::TimestampUs{});
    menu.render(link.client, display, coretx::TimestampUs{});
    expected.clear();
    expected.text(0, md::header_y, "Folder");
    require(matches(expected, 0, 8, 0, 122), "subfolder name remains visible");
    expected.clear();
    require(matches(expected, unused_y, md::help_y), "command has no second footer");
    require(value_matches("Status", 0, true), "command information is right aligned");
    menu.handle(Key::down, link.client, coretx::TimestampUs{});
    menu.render(link.client, display, coretx::TimestampUs{});
    expected.clear();
    require(matches(expected, unused_y, md::help_y), "numeric units have no second footer");
    require(value_matches("12 Hz", 1, true), "numeric value and unit are right aligned");
    link.client.transport_lost();
    menu.render(link.client, display, coretx::TimestampUs{});
    expected.clear();
    expected.small_text(0, md::help_y, md::tr::crsf_link);
    require(matches(expected, md::help_y, coretx::ui::Framebuffer::height),
            "errors remain in the normal footer");
}

void progressive_menu_and_editing() {
    using coretx::firmware::Key;
    namespace md = coretx::firmware::crsf_menu_detail;
    Link link{};
    coretx::firmware::CrsfMenu menu{};
    menu.open(link.client, coretx::TimestampUs{});
    link.start(2);
    menu.handle(Key::cancel, link.client, coretx::TimestampUs{});
    require(link.client.device_count() == 1, "Back to the device list preserves discovery");
    coretx::ui::Framebuffer devices{};
    coretx::ui::Framebuffer later{};
    menu.render(link.client, devices, coretx::TimestampUs{});
    menu.render(link.client, later, coretx::TimestampUs{200'000});
    require(devices.bytes() == later.bytes(), "populated device list has no discovery spinner");
    menu.handle(Key::ok, link.client, coretx::TimestampUs{});
    link.request(0);
    link.entry(0, folder(0, {1, 2}));
    coretx::ui::Framebuffer pending{};
    menu.render(link.client, pending, coretx::TimestampUs{});
    link.request(1);
    constexpr char label[] = "Long parameter name";
    Bytes definition{0, c::CRSF_UINT8};
    string(definition, label);
    definition.insert(definition.end(), {12, 0, 100, 0, 0});
    link.entry(1, definition);
    coretx::ui::Framebuffer progressive{};
    menu.render(link.client, progressive, coretx::TimestampUs{});
    require(progressive.bytes() != pending.bytes(), "menu updates before folder completes");
    coretx::ui::Framebuffer selected_value{};
    const auto value_x = md::value_right - 2 * md::value_character_width;
    selected_value.rectangle(value_x, md::list_y - 1, md::value_right - value_x + 1,
                             md::row_height);
    selected_value.small_text(value_x, md::list_y + 2, "12", false);
    for (int y{md::list_y + 2}; y < md::list_y + md::row_height - 1; ++y) {
        for (int x{value_x}; x <= md::value_right; ++x) {
            require(progressive.pixel_at(x, y) == selected_value.pixel_at(x, y),
                    "selected parameter value remains visible at the right edge");
        }
    }
    if constexpr (coretx::ui::Framebuffer::width > 128) {
        coretx::ui::Framebuffer selected_label{};
        selected_label.rectangle(0, md::list_y - 1, value_x, md::row_height);
        selected_label.text(1, md::list_y, label, false);
        for (int y{md::list_y}; y < md::list_y + md::row_height - 1; ++y) {
            for (int x{73}; x < 1 + 6 * static_cast<int>(sizeof(label) - 1); ++x) {
                require(progressive.pixel_at(x, y) == selected_label.pixel_at(x, y),
                        "wide menu draws the selected label beyond twelve characters");
            }
        }
    }
    coretx::ui::Framebuffer staged{};
    for (std::uint8_t band{0}; band < 8; ++band) {
        staged.clip_page(band);
        menu.render(link.client, staged, coretx::TimestampUs{});
    }
    require(staged.bytes() == progressive.bytes(), "band rendering matches full config menu");
    menu.handle(Key::ok, link.client, coretx::TimestampUs{});
    menu.handle(Key::up, link.client, coretx::TimestampUs{});
    require(link.client.parameter(1)->value == 12, "edit is a draft until confirmed");
    menu.handle(Key::cancel, link.client, coretx::TimestampUs{});
    coretx::ui::Framebuffer cancelled{};
    menu.render(link.client, cancelled, coretx::TimestampUs{});
    require(cancelled.bytes() == progressive.bytes(), "cancel restores displayed value");
    menu.handle(Key::ok, link.client, coretx::TimestampUs{});
    menu.handle(Key::up, link.client, coretx::TimestampUs{});
    menu.handle(Key::ok, link.client, coretx::TimestampUs{});
    require(link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound) == 8,
            "menu writes asynchronously");
    require(link.outbound[6] == 13, "menu increment encoded");
    link.reply(0x2D, {1, 13});
    require(link.client.busy(), "activity resumes for full folder refresh");
    menu.handle(Key::cancel_long, link.client, coretx::TimestampUs{});
    require(!menu.visible() && (link.client.mode() == cfg::Mode::closed), "leaving cancels loader");

    std::array<char, 24> buffer{};
    require(coretx::firmware::crsf_menu_detail::number(buffer, -125, 2) == "-1.25",
            "fixed-point decimal presentation");
    require(coretx::firmware::crsf_menu_detail::number(buffer, 4'294'967'295LL, 0) == "4294967295",
            "unsigned 32-bit presentation");
}
void dashboard_touch_rows_and_transactions() {
    using coretx::firmware::Key;
    Link link{};
    coretx::firmware::CrsfMenu menu{};
    menu.open(link.client, coretx::TimestampUs{});
    link.start(3);
    link.entry(0, folder(0, {1, 2, 3}));
    for (const std::uint8_t id : {std::uint8_t{1}, std::uint8_t{2}, std::uint8_t{3}}) {
        link.request(id);
        link.entry(id, number(0));
    }
    const auto now = coretx::TimestampUs{link.clock};
    menu.handle(Key::down, link.client, now);
    menu.handle(Key::down, link.client, now);
    menu.handle(Key::ok, link.client, now);
    require(menu.editing(), "OK edits the selected row");
    menu.handle(Key::up, link.client, now);
    menu.handle(Key::cancel, link.client, now);
    require(!menu.editing() && !link.client.pending_write(), "Back discards an unconfirmed edit");
    menu.handle(Key::up, link.client, now);
    coretx::ui::Framebuffer display{};
    menu.render(link.client, display, now, false, coretx::ui::tr::crsf_dashboard_help, true);
    coretx::ui::Framebuffer footer{};
    footer.compact(false);
    footer.clear();
    footer.small_text_centered(0, 64, 58, coretx::ui::tr::touch_edit_ok);
    footer.small_text_centered(64, 64, 58, coretx::ui::tr::touch_back);
    for (int y{56}; y < 64; ++y) {
        for (int x{0}; x < 128; ++x) {
            require(display.pixel_at(x, y) == footer.pixel_at(x, y),
                    "touch footer labels the OK and Back halves");
        }
    }
    coretx::ui::Framebuffer plain{};
    menu.render(link.client, plain, now, false, coretx::ui::tr::crsf_dashboard_help, false);
    menu.handle(Key::ok, link.client, now);
    menu.handle(Key::up, link.client, now);
    menu.handle(Key::ok_long, link.client, now);
    require(link.client.pending_write(), "OK confirms the selected field");

    menu.suspend(link.client);
    require(!menu.visible() && link.client.pending_write(),
            "horizontal page navigation preserves a queued parameter write");
    menu.resume(link.client, now);
    require(menu.visible() && link.client.pending_write(),
            "returning before completion does not restart discovery or lose a write");
    menu.suspend(link.client);
    require(link.client.next_frame(now, link.outbound) == 8 && link.outbound[5] == 2 &&
                link.outbound[6] == 13,
            "the tapped row's write is transmitted while off-page");
    link.reply(0x2D, {2, 13});
    menu.suspend(link.client);
    require(link.client.mode() == cfg::Mode::closed,
            "configuration polling stops after the background transaction finishes");
    menu.resume(link.client, coretx::TimestampUs{link.clock});
    menu.back(link.client, coretx::TimestampUs{link.clock});
    require(menu.visible() && link.client.view_mode() == cfg::Mode::devices,
            "Back at the parameter root returns to device selection");
    menu.back(link.client, coretx::TimestampUs{link.clock});
    require(menu.visible(), "Back at the device root cannot strand the embedded dashboard");
    link.start(1);
    link.entry(0, folder(0, {1}));
    link.request(1);
    link.entry(1, command(0));
    menu.handle(Key::ok, link.client, coretx::TimestampUs{link.clock});
    const auto running = link.client.command();
    menu.suspend(link.client);
    menu.resume(link.client, coretx::TimestampUs{link.clock});
    require((running != cfg::Command::idle) && (link.client.command() == running),
            "page changes do not abandon asynchronous module commands");
}

void dashboard_header_and_help() {
    Link link{};
    link.start(1);
    coretx::firmware::CrsfMenu menu{};
    coretx::ui::Framebuffer inactive{}, active{}, footer{};
    namespace md = coretx::firmware::crsf_menu_detail;
    menu.render(link.client, inactive, coretx::TimestampUs{link.clock});
    menu.render(link.client, active, coretx::TimestampUs{link.clock}, true,
                md::tr::crsf_dashboard_active_help);
    for (int y{0}; y < md::row_height; ++y) {
        for (int x{0}; x < coretx::ui::Framebuffer::width; ++x) {
            require(inactive.pixel_at(x, y) != active.pixel_at(x, y),
                    "active dashboard inverts the entire header including spinner");
        }
    }
    footer.small_text(0, md::help_y, md::tr::crsf_dashboard_active_help);
    for (int y{md::help_y}; y < coretx::ui::Framebuffer::height; ++y) {
        for (int x{0}; x < coretx::ui::Framebuffer::width; ++x) {
            require(footer.pixel_at(x, y) == active.pixel_at(x, y),
                    "active dashboard advertises exit rather than long-OK reload");
        }
    }
    link.client.transport_lost();
    menu.render(link.client, active, coretx::TimestampUs{link.clock}, true,
                md::tr::crsf_dashboard_active_help);
    footer.clear();
    footer.small_text(0, md::help_y, md::tr::crsf_link);
    for (int y{md::help_y}; y < coretx::ui::Framebuffer::height; ++y) {
        for (int x{0}; x < coretx::ui::Framebuffer::width; ++x) {
            require(footer.pixel_at(x, y) == active.pixel_at(x, y),
                    "dashboard navigation help never masks transport errors");
        }
    }
}

void two_link_menu_discovery_and_isolation() {
    using coretx::firmware::Key;
    using coretx::firmware::CrsfDiscoveryClient;
    using Menu = coretx::firmware::MultiCrsfMenu<3>;
    static_assert(sizeof(CrsfDiscoveryClient) < 2048);
    static_assert(sizeof(Menu) < 512);
    ClientLink<CrsfDiscoveryClient> m1{}, m2{};
    Link shared{};
    Menu menu{};
    const Menu::Discoveries discoveries{&m1.client, &m2.client};
    auto now = coretx::TimestampUs{};
    const auto handle = [&](const Key key) {
        menu.handle(key, shared.client, discoveries, now);
    };
    const auto info = [](auto& link, const char* name, const std::uint8_t address) {
        Bytes data{};
        string(data, name);
        data.resize(data.size() + 14);
        data[data.size() - 2] = 1;
        link.reply(c::CRSF_FRAMETYPE_DEVICE_INFO, data, address);
    };
    const auto address = c::CRSF_ADDRESS_CRSF_TRANSMITTER;
    menu.open(shared.client, discoveries, now);
    require(menu.at_device_root(shared.client, discoveries) && menu.device_count() == 0,
            "empty combined list remains at device root");
    handle(Key::ok);
    require(!menu.selected_link(), "empty list cannot bind a client");
    require(m1.client.next_frame(now, m1.outbound) == 6 &&
                m2.client.next_frame(now, m2.outbound) == 6,
            "both discovery clients ping independently");
    info(m1, "First", address);
    info(m2, "Second", address);
    handle(Key::none);
    require(menu.device_count() == 2 && menu.device(0) == Menu::Identity{0, address} &&
                menu.device(1) == Menu::Identity{1, address},
            "same address on two links creates distinct device rows");
    handle(Key::down);
    info(m1, "Another", 0xC0);
    handle(Key::none);
    require(menu.selected_device() == Menu::Identity{1, address},
            "focus follows identity when the other link adds a device");
    handle(Key::ok);
    require(menu.selected_link() == 1 && shared.client.mode() == cfg::Mode::devices,
            "selection binds shared client before starting discovery");
    const auto spinner_moves = [&] {
        coretx::ui::Framebuffer first{}, next{};
        menu.render(shared.client, discoveries, first, now);
        menu.render(shared.client, discoveries, next, coretx::TimestampUs{200'000});
        constexpr int right = coretx::ui::Framebuffer::width - 19;
        for (int y{}; y < 10; ++y) {
            for (int x{right - 6}; x < right; ++x) {
                if (first.pixel_at(x, y) != next.pixel_at(x, y)) {
                    return true;
                }
            }
        }
        return false;
    };
    require(spinner_moves(), "connecting spinner is visible to the left of the link badge");
    require(shared.client.next_frame(now, shared.outbound) == 6, "selected link pings shared client");
    info(shared, "Second", address);
    handle(Key::none);
    require(shared.client.mode() == cfg::Mode::parameters && menu.selected_link() == 1,
            "matching reply enters parameters on selected link");
    require(spinner_moves(), "parameter loading spinner is visible to the left of the link badge");
    shared.request(0);
    shared.entry(0, folder(0, {1}));
    shared.request(1);
    shared.entry(1, number(0, 23));
    require(!spinner_moves(), "loaded parameters do not animate the spinner");
    coretx::ui::Framebuffer display{}, badge{};
    menu.render(shared.client, discoveries, display, now);
    badge.rectangle(coretx::ui::Framebuffer::width - 19, 0, 19, 10);
    badge.text(coretx::ui::Framebuffer::width - 18, 0, "M2", false);
    for (int y{}; y < 10; ++y) {
        for (int x{coretx::ui::Framebuffer::width - 19}; x < coretx::ui::Framebuffer::width; ++x) {
            require(display.pixel_at(x, y) == badge.pixel_at(x, y),
                    "parameter header always identifies the active link");
        }
    }
    handle(Key::ok);
    handle(Key::up);
    handle(Key::ok);
    require(shared.client.pending_write() && !m1.client.pending_write() && !m2.client.pending_write(),
            "editing sends only through the shared client");
    menu.suspend(shared.client, discoveries);
    require(shared.client.pending_write() && menu.selected_link() == 1,
            "suspension preserves the bound pending write");
    menu.resume(shared.client, discoveries, now);
    require(shared.client.next_frame(now, shared.outbound) == 8 && shared.outbound[5] == 1 &&
                shared.outbound[6] == 24,
            "selected device write remains on the bound client");
    shared.reply(c::CRSF_FRAMETYPE_PARAMETER_WRITE, {1, 24}, address);
    shared.request(0);
    shared.entry(0, folder(0, {1}));
    shared.request(1);
    shared.entry(1, number(0, 24));
    menu.back(shared.client, discoveries, now);
    require(!menu.selected_link() && menu.selected_device() == Menu::Identity{1, address},
            "back releases shared client and retains selected identity");
    handle(Key::ok);
    require(menu.selected_link() == 1 && shared.client.mode() == cfg::Mode::parameters &&
                shared.client.parameter(1) && shared.client.parameter(1)->value == 24 &&
                shared.client.next_frame(now, shared.outbound) == 0,
            "reselecting the same device shows cached parameters without a read");
    handle(Key::cancel_long);
    require(!menu.visible() && !menu.selected_link(), "long back exits parameters");
    menu.open(shared.client, discoveries, now);
    info(m1, "Second", address);
    info(m2, "Second", address);
    handle(Key::none);
    handle(Key::down);
    handle(Key::down);
    handle(Key::ok);
    require(menu.selected_link() == 1, "reopened menu selects M2");
    require(shared.client.mode() == cfg::Mode::parameters, "M2 opens its cached tree");
    require(shared.client.parameter(1).has_value(), "M2 keeps its cached parameter");
    require(shared.client.next_frame(now, shared.outbound) == 0,
            "reopening the menu does not reread unchanged parameters");
    menu.back(shared.client, discoveries, now);
    info(m2, "Replacement", address);
    handle(Key::ok);
    require(shared.client.next_frame(now, shared.outbound) == 6,
            "identity change at the same address invalidates the parameter cache");
    info(shared, "Replacement", address);
    handle(Key::none);
    shared.request(0);
    shared.entry(0, folder(0, {1}));
    shared.request(1);
    shared.entry(1, number(0, 25));
    menu.back(shared.client, discoveries, now);
    info(m1, "Replacement", address);
    info(m1, "Another", 0xC0);
    handle(Key::up);
    handle(Key::up);
    handle(Key::ok);
    require(menu.selected_link() == 0, "same address can subsequently bind the other link");
    require(shared.client.next_frame(now, shared.outbound) == 6, "new link starts fresh discovery");
    info(shared, "Replacement", address);
    handle(Key::none);
    require(!shared.client.parameter(1), "parameter cache is not reused across links");
    shared.client.transport_lost();
    menu.back(shared.client, discoveries, now);
    require(!menu.selected_link() && menu.visible(), "link failure can return to combined list");
    m1.client.transport_lost();
    handle(Key::ok);
    require(!menu.selected_link(), "failed discovery link cannot be selected");
    handle(Key::down);
    handle(Key::down);
    handle(Key::ok);
    require(menu.selected_link() == 1 && shared.client.parameter(1) &&
                shared.client.parameter(1)->value == 25 &&
                shared.client.next_frame(now, shared.outbound) == 0,
            "other link keeps its cached parameters after switching links and losing M1");
    menu.back(shared.client, discoveries, now);
    info(m2, "Unresponsive", address);
    handle(Key::ok);
    now = coretx::TimestampUs{3'000'000};
    coretx::ui::Framebuffer timeout{}, expected_timeout{};
    menu.render(shared.client, discoveries, timeout, now);
    expected_timeout.small_text(0, coretx::firmware::crsf_menu_detail::list_y,
                                coretx::ui::tr::crsf_timeout);
    for (int y{12}; y < 20; ++y) {
        for (int x{}; x < coretx::ui::Framebuffer::width; ++x) {
            require(timeout.pixel_at(x, y) == expected_timeout.pixel_at(x, y),
                    "unanswered selection reports a timeout");
        }
    }
    menu.back(shared.client, discoveries, now);
    require(menu.at_device_root(shared.client, discoveries), "cancel releases stalled selection");
}

void dashboard_prefetch_uses_the_configuration_cache() {
    using coretx::firmware::Key;
    using coretx::firmware::CrsfDiscoveryClient;
    using Menu = coretx::firmware::MultiCrsfMenu<2>;
    ClientLink<CrsfDiscoveryClient> m1{}, m2{};
    Link shared{};
    Menu menu{};
    const Menu::Discoveries discoveries{&m1.client, &m2.client};
    coretx::TimestampUs now{100'000};
    const auto background = [&](const bool enabled) {
        menu.service_background(shared.client, discoveries, now, enabled);
    };
    background(false);
    require(m1.client.next_frame(now, m1.outbound) == 0 && !menu.selected_link(),
            "disabled dashboard does not start CRSF discovery");
    background(true);
    require(m1.client.next_frame(now, m1.outbound) == 6 &&
                m2.client.next_frame(now, m2.outbound) == 6 && !menu.visible(),
            "enabled dashboard discovers both links without an open menu");
    const auto address = c::CRSF_ADDRESS_CRSF_TRANSMITTER;
    const auto info = [&](auto& link, const std::uint8_t source) {
        Bytes data{};
        string(data, "Module");
        data.resize(data.size() + 14);
        data[data.size() - 2] = 1;
        link.reply(c::CRSF_FRAMETYPE_DEVICE_INFO, data, source);
    };
    info(m1, address);
    info(m2, address);
    for (std::size_t link{}; link < 2; ++link) {
        now = coretx::TimestampUs{now.count() + 100'000U};
        background(true);
        require(menu.selected_link() == link, "one background parameter client rotates across links");
        shared.request(0);
        shared.entry(0, folder(0, {1}));
        shared.request(1);
        shared.entry(1, number(0, static_cast<std::uint8_t>(17U + link)));
    }
    now = coretx::TimestampUs{now.count() + 100'000U};
    background(true);
    require(!menu.selected_link(), "prefetch stops when both cached trees are complete");
    info(m2, 0xC0);
    now = coretx::TimestampUs{now.count() + 100'000U};
    background(true);
    require(menu.selected_link() == 1, "new device starts background loading");
    shared.request(0);
    menu.open(shared.client, discoveries, now);
    menu.handle(Key::ok, shared.client, discoveries, now);
    require(menu.selected_link() == 0 && shared.client.parameter(1) &&
                shared.client.parameter(1)->value == 17 &&
                shared.client.next_frame(now, shared.outbound) == 0,
            "configuration preempts background loading and immediately uses cached parameters");
    menu.back(shared.client, discoveries, now);
    menu.handle(Key::cancel, shared.client, discoveries, now);
    background(false);
    require(!menu.visible() && !menu.selected_link() &&
                m2.client.next_frame(now, m2.outbound) == 0,
            "disabling the dashboard stops discovery after closing the configuration");
}

void routed_write_refreshes_only_its_folder() {
    Link link{};
    cfg::Device device{};
    device.address = c::CRSF_ADDRESS_CRSF_TRANSMITTER;
    device.parameters = 4;
    require(link.client.select_routed(device, 0), "open routed tree");
    link.request(0);
    link.entry(0, folder(0, {1, 2}));
    link.request(1);
    link.entry(1, folder(0, {3, 4}));
    link.request(2);
    link.entry(2, number(0, 7));
    link.request(3);
    link.entry(3, number(1, 5));
    link.request(4);
    link.entry(4, number(1, 6));
    require(link.client.write(3, 9), "write nested parameter from outside its folder");
    (void)link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound);
    link.reply(c::CRSF_FRAMETYPE_PARAMETER_WRITE, {3, 9}, device.address);
    require(link.client.parameter(2) && link.client.parameter(2)->value == 7,
            "a write keeps parameters in other folders");
    link.client.enter(1);
    link.request(1);
    link.entry(1, folder(0, {3}));
    link.request(3);
    link.entry(3, number(1, 9));
    require(link.client.count() == 1 && !link.client.parameter(4) &&
                link.client.next_frame(coretx::TimestampUs{link.clock}, link.outbound) == 0,
            "folder refresh removes disappeared entries and does not reload the rest of the tree");
    link.client.transport_lost();
    link.client.close();
    require(link.client.select_routed(device, 0, true) && link.client.parameter(3) &&
                !link.client.write(3, 8),
            "reconnected values remain readable but must be refreshed before writing");
    link.request(0);
    link.entry(0, folder(0, {1, 2}));
    link.client.enter(1);
    link.request(1);
    link.entry(1, folder(0, {3}));
    link.request(3);
    while (!link.client.failed(3) && link.clock < 20'000'000U) {
        link.clock += 1'000'000U;
        link.client.service(coretx::TimestampUs{link.clock});
        if (!link.client.failed(3)) {
            link.request(3);
        }
    }
    require(link.client.failed(3) && !link.client.write(3, 8),
            "a failed revalidation cannot make a stale value writable");
}

void three_link_menu() {
    using coretx::firmware::CrsfDiscoveryClient;
    using Menu = coretx::firmware::MultiCrsfMenu<3>;
    using coretx::firmware::Key;
    ClientLink<CrsfDiscoveryClient> m1{}, m2{}, m3{};
    Link shared{};
    Menu menu{};
    const Menu::Discoveries discoveries{&m1.client, &m2.client, &m3.client};
    coretx::TimestampUs now{};
    const auto handle = [&](const Key key) {
        menu.handle(key, shared.client, discoveries, now);
    };
    const auto info = [](auto& link, const char* name, const std::uint8_t address) {
        Bytes data{};
        string(data, name);
        data.resize(data.size() + 14);
        data[data.size() - 2] = 1;
        link.reply(c::CRSF_FRAMETYPE_DEVICE_INFO, data, address);
    };
    const auto address = c::CRSF_ADDRESS_CRSF_TRANSMITTER;
    menu.open(shared.client, discoveries, now);
    require(menu.at_device_root(shared.client, discoveries),
            "three-link menu opens at root");
    for (auto* link : {&m1, &m2, &m3}) {
        require(link->client.next_frame(now, link->outbound) == 6,
                "each link independently discovers devices");
        info(*link, "Device", address);
    }
    handle(Key::none);
    require(menu.device_count() == 3 && menu.device(2) == Menu::Identity{2, address},
            "identical addresses on all three links are distinct");
    handle(Key::down);
    handle(Key::down);
    info(m1, "New", 0xC0);
    handle(Key::none);
    require(menu.selected_device() == Menu::Identity{2, address},
            "third-link focus survives discovery on another link");
    m2.client.transport_lost();
    handle(Key::ok);
    require(menu.selected_link() == 2 && shared.client.next_frame(now, shared.outbound) == 6,
            "third link binds the exclusive shared client despite another link failing");
    info(shared, "Device", address);
    handle(Key::none);
    shared.request(0);
    shared.entry(0, folder(0, {1}));
    shared.request(1);
    shared.entry(1, number(0, 23));
    coretx::ui::Framebuffer display{}, badge{};
    menu.render(shared.client, discoveries, display, now);
    badge.rectangle(coretx::ui::Framebuffer::width - 19, 0, 19, 10);
    badge.text(coretx::ui::Framebuffer::width - 18, 0, "M3", false);
    for (int y{}; y < 10; ++y) {
        for (int x{coretx::ui::Framebuffer::width - 19}; x < coretx::ui::Framebuffer::width; ++x) {
            require(display.pixel_at(x, y) == badge.pixel_at(x, y), "third-link badge displayed");
        }
    }
    require(menu.value_input(shared.client).id ==
                ((0x50000000U + (std::uint32_t{address} << 8) + 1U) ^ 0x04000000U),
            "third link has its own web input identity");
    handle(Key::ok);
    handle(Key::up);
    handle(Key::ok);
    require(shared.client.pending_write() && !m3.client.pending_write(),
            "third-link edit uses only the shared client");
    menu.suspend(shared.client, discoveries);
    menu.resume(shared.client, discoveries, now);
    require(menu.selected_link() == 2 && shared.client.next_frame(now, shared.outbound) == 8,
            "third-link write and routing survive suspension");
    shared.reply(c::CRSF_FRAMETYPE_PARAMETER_WRITE, {1, 24}, address);
    menu.back(shared.client, discoveries, now);
    require(!menu.selected_link() && menu.selected_device() == Menu::Identity{2, address},
            "back releases shared client and retains third-link focus");
    handle(Key::ok_long);
    require(m2.client.error() == cfg::Error::none, "retry restarts failed discovery independently");
    menu.close(shared.client, discoveries);
    require(m1.client.mode() == cfg::Mode::closed && m2.client.mode() == cfg::Mode::closed &&
                m3.client.mode() == cfg::Mode::closed,
            "closing stops all discoveries");
}

void four_link_menu() {
    using coretx::firmware::CrsfDiscoveryClient;
    using coretx::firmware::Key;
    using Menu = coretx::firmware::MultiCrsfMenu<4>;
    std::array<ClientLink<CrsfDiscoveryClient>, 4> links{};
    Menu::Discoveries discoveries{};
    Menu::ConstDiscoveries constant{};
    for (std::size_t i{}; i < links.size(); ++i) {
        discoveries[i] = &links[i].client;
        constant[i] = &links[i].client;
    }
    Link shared{};
    Menu menu{};
    coretx::TimestampUs now{};
    const auto handle = [&](const Key key) { menu.handle(key, shared.client, discoveries, now); };
    const auto info = [](auto& link, const char* name, const std::uint8_t address) {
        Bytes data{};
        string(data, name);
        data.resize(data.size() + 14);
        data[data.size() - 2] = 1;
        link.reply(c::CRSF_FRAMETYPE_DEVICE_INFO, data, address);
    };
    const auto address = c::CRSF_ADDRESS_CRSF_TRANSMITTER;
    menu.open(shared.client, discoveries, now);
    require(menu.at_device_root(shared.client, constant), "array menu opens at device root");
    for (auto& link : links) {
        require(link.client.next_frame(now, link.outbound) == 6, "each discovery pings");
        info(link, "Device", address);
    }
    handle(Key::none);
    require(menu.device_count() == 4 && menu.device(3) == Menu::Identity{3, address},
            "four identical device addresses remain distinct");
    require(!menu.device(4), "out-of-range device lookup is explicit");
    handle(Key::down);
    handle(Key::down);
    handle(Key::down);
    info(links[0], "New", 0xC0);
    handle(Key::none);
    require(menu.selected_device() == Menu::Identity{3, address}, "fourth-link focus is stable");
    links[3].client.transport_lost();
    coretx::ui::Framebuffer display{}, footer{};
    menu.render(shared.client, constant, display, now);
    footer.small_text(0, coretx::firmware::crsf_menu_detail::help_y, "M4");
    footer.small_text(10, coretx::firmware::crsf_menu_detail::help_y, coretx::ui::tr::crsf_link);
    for (int y{58}; y < 64; ++y) {
        for (int x{}; x < coretx::ui::Framebuffer::width; ++x) {
            require(display.pixel_at(x, y) == footer.pixel_at(x, y), "fourth failure is labelled");
        }
    }
    handle(Key::ok);
    require(!menu.selected_link(), "failed fourth discovery cannot be selected");
    for (std::size_t i{}; i < 3; ++i) {
        links[i].client.transport_lost();
    }
    menu.render(shared.client, discoveries, display, now);
    footer.clear();
    footer.small_text(0, coretx::firmware::crsf_menu_detail::help_y, "M1/M2/M3/M4");
    footer.small_text(44, coretx::firmware::crsf_menu_detail::help_y, coretx::ui::tr::crsf_link);
    for (int y{58}; y < 64; ++y) {
        for (int x{}; x < coretx::ui::Framebuffer::width; ++x) {
            require(display.pixel_at(x, y) == footer.pixel_at(x, y), "all four failures are labelled");
        }
    }
    handle(Key::ok_long);
    for (auto& link : links) {
        require(link.client.error() == cfg::Error::none, "each failed discovery retries");
        info(link, "Device", address);
    }
    handle(Key::none);
    handle(Key::ok);
    require(menu.selected_link() == 3 && shared.client.next_frame(now, shared.outbound) == 6,
            "fourth link binds shared client");
    info(shared, "Device", address);
    handle(Key::none);
    shared.request(0);
    shared.entry(0, folder(0, {1}));
    shared.request(1);
    shared.entry(1, number(0, 23));
    menu.render(shared.client, constant, display, now);
    coretx::ui::Framebuffer badge{};
    badge.rectangle(coretx::ui::Framebuffer::width - 19, 0, 19, 10);
    badge.text(coretx::ui::Framebuffer::width - 18, 0, "M4", false);
    for (int y{}; y < 10; ++y) {
        for (int x{coretx::ui::Framebuffer::width - 19}; x < coretx::ui::Framebuffer::width; ++x) {
            require(display.pixel_at(x, y) == badge.pixel_at(x, y), "fourth link badge displayed");
        }
    }
    require(menu.value_input(shared.client).id ==
                ((0x50000000U + (std::uint32_t{address} << 8) + 1U) ^ 0x06000000U),
            "fourth link has a distinct web input identity");
    menu.suspend(shared.client, discoveries);
    menu.resume(shared.client, discoveries, now);
    menu.back(shared.client, discoveries, now);
    handle(Key::up);
    handle(Key::up);
    handle(Key::up);
    handle(Key::up);
    handle(Key::ok);
    require(menu.selected_link() == 0 && shared.client.next_frame(now, shared.outbound) == 6,
            "first link can bind after fourth");
    info(shared, "Device", address);
    handle(Key::none);
    require(!shared.client.parameter(1), "same-address parameter caches are isolated by link");
    shared.client.transport_lost();
    menu.back(shared.client, discoveries, now);
    require(!menu.selected_link() && menu.visible(), "shared transport failure returns to root");
    menu.close(shared.client, discoveries);
    for (const auto& link : links) {
        require(link.client.mode() == cfg::Mode::closed, "all four discovery clients close");
    }
}

void many_link_error_label() {
    using Menu = coretx::firmware::MultiCrsfMenu<130>;
    using Discovery = coretx::firmware::CrsfDiscoveryClient;
    ClientLink<Discovery> last{};
    Link shared{};
    Menu menu{};
    Menu::Discoveries clients{};
    Menu::ConstDiscoveries constant{};
    clients[129] = &last.client;
    constant[129] = &last.client;
    menu.open(shared.client, clients, coretx::TimestampUs{});
    last.client.transport_lost();
    coretx::ui::Framebuffer display{}, footer{};
    menu.render(shared.client, constant, display, coretx::TimestampUs{});
    footer.small_text(0, coretx::firmware::crsf_menu_detail::help_y, "M130");
    footer.small_text(18, coretx::firmware::crsf_menu_detail::help_y, coretx::ui::tr::crsf_link);
    for (int y{58}; y < 64; ++y) {
        for (int x{}; x < coretx::ui::Framebuffer::width; ++x) {
            require(display.pixel_at(x, y) == footer.pixel_at(x, y),
                    "failure beyond bit 31 is labelled without overflow");
        }
    }
    menu.handle(coretx::firmware::Key::ok_long, shared.client, clients, coretx::TimestampUs{});
    const auto address = c::CRSF_ADDRESS_CRSF_TRANSMITTER;
    const auto info = [address](auto& link) {
        Bytes data{};
        string(data, "Device");
        data.resize(data.size() + 14);
        data[data.size() - 2] = 1;
        link.reply(c::CRSF_FRAMETYPE_DEVICE_INFO, data, address);
    };
    info(last);
    menu.handle(coretx::firmware::Key::none, shared.client, clients, coretx::TimestampUs{});
    menu.handle(coretx::firmware::Key::ok, shared.client, clients, coretx::TimestampUs{});
    require(menu.selected_link() == 129, "link indices beyond one byte of bit flags bind");
    require(shared.client.next_frame(coretx::TimestampUs{}, shared.outbound) == 6, "shared ping");
    info(shared);
    menu.handle(coretx::firmware::Key::none, shared.client, clients, coretx::TimestampUs{});
    shared.request(0);
    shared.entry(0, folder(0, {1}));
    shared.request(1);
    shared.entry(1, number(0, 23));
    require(menu.value_input(shared.client).id ==
                ((0x50000000U + (std::uint32_t{address} << 8) + 1U) ^ 0x02020000U),
            "web input identities distinguish links above 127");
}
#if CORETX_ELRS_BIND_MANAGER
void native_elrs_bind_dashboard() {
    namespace fw = coretx::firmware;
    using fw::Key;
    using coretx::TimestampUs;
    struct History {
        bool pending{};
        bool cached{};
        std::string phrase{};
        bool busy() const { return pending; }
        bool error() const { return false; }
        std::uint8_t count() const { return phrase.empty() ? 0 : 1; }
        bool add(std::string_view value) { phrase = value; return true; }
        bool read(unsigned, std::span<char> buffer) {
            if (!cached) { pending = true; return false; }
            std::ranges::copy(phrase, buffer.begin());
            buffer[phrase.size()] = 0;
            return true;
        }
        bool remove(unsigned) { return clear(); }
        bool clear() { phrase.clear(); return true; }
    } history;
    fw::ElrsBindDashboard dashboard{};
    coretx::ui::Framebuffer clean{}, previous{};
    dashboard.render(clean, history, "BT");
    previous.rectangle(0, 0, previous.width, previous.height);
    for (std::uint8_t band = 0; band < previous.height / 8; ++band) {
        previous.clip_page(band);
        dashboard.render(previous, history, "BT");
        previous.reset_clip();
    }
    require(std::ranges::equal(clean.bytes(), previous.bytes()),
            "ELRS dashboard clears the previous CRSF page in a banded redraw");
    fw::CrsfLink<cfg::CompactClient> first{}, second{};
    const auto endpoint = [&](unsigned link, fw::ElrsBindTarget target) -> const void* {
        if (target != fw::ElrsBindTarget::tx) return nullptr;
        return link == 0 ? &first.configuration() : &second.configuration();
    };
    const auto press = [&](Key key) { return dashboard.handle(key, history, endpoint, 2); };
    const auto down = [&](unsigned count) {
        while (count-- != 0) press(Key::down);
    };
    auto& bind = fw::elrs_bind_transport;
    press(Key::ok); // Select M2.
    down(4);
    press(Key::ok);
    press(Key::up); // Enter A.
    press(Key::ok_long);
    down(1);
    press(Key::ok);
    require(dashboard.active() && !bind.busy(), "ELRS dashboard requires long confirmation");
    press(Key::cancel);
    require(!dashboard.active() && !bind.busy(), "ELRS dashboard cancel drops a pending write");
    press(Key::ok);
    press(Key::ok_long);
    require(first.bind_frame_size() == 0 && second.prepare_bind_frame() == 11 &&
                second.frame[9] == 'A',
            "ELRS dashboard writes the entered phrase to the selected module");
    second.bind_frame_sent(TimestampUs{});
    bind.cancel();
    down(2);
    press(Key::ok);
    require(history.phrase == "A", "ELRS dashboard saves a transmitted phrase on request");
    dashboard.reset();
    down(6);
    press(Key::ok);
    press(Key::ok);
    require(history.pending && dashboard.active(), "ELRS history selection queues asynchronous load");
    history.pending = false;
    history.cached = true;
    dashboard.service(history);
    require(!dashboard.active(), "ELRS history load completes without a key press");
    press(Key::up);
    press(Key::ok);
    press(Key::ok_long);
    require(first.prepare_bind_frame() == 11 && first.frame[9] == 'A',
            "ELRS dashboard can resend a loaded history entry");
    dashboard.reset();
}

void native_elrs_bind_transport() {
    namespace fw = coretx::firmware;
    using fw::ElrsBindStatus;
    using fw::ElrsBindTarget;
    using coretx::TimestampUs;
    auto& bind = fw::elrs_bind_transport;
    fw::CrsfLink<cfg::CompactClient> active{}, other{};
    const auto endpoint = &active.configuration();
    const auto push_uid = [](auto& link, std::uint8_t source, TimestampUs at, bool corrupt = false) {
        // ELRS sends the MSP checksum before the outer CRSF CRC.
        std::array<std::uint8_t, 17> reply{
            0xC8, 15, 0x7B, 0xEA, source, 0x30, 7, 0x2D, 0, 1, 2, 3, 4, 5, 6, 0x2D, 0};
        reply.back() = static_cast<std::uint8_t>(c::crc8(std::span{reply}.subspan(2, 14)) ^ corrupt);
        for (const auto byte : reply) link.receive(byte, at);
    };
    require(active.bind_frame_size() == 0 && other.bind_frame_size() == 0, "ELRS idle is silent");
    require(bind.bind_tx(endpoint) && bind.busy(), "ELRS bind queued");
    require(other.prepare_bind_frame() == 0, "ELRS bind never prepared by other link");
    constexpr std::array<std::uint8_t, 9> command{0xEE, 7, 0x32, 0xEE, 0xEA, 0x10, 1, 0x14, 0xEB};
    require(active.prepare_bind_frame() == command.size() &&
                std::equal(command.begin(), command.end(), active.frame.begin()) &&
                bind.status() == ElrsBindStatus::sending,
            "ELRS bind command has both checksums and preparation doesn't mark sent");
    active.bind_frame_sent({});
    require(!bind.busy() && bind.status() == ElrsBindStatus::sent && !bind.write_transmitted(),
            "ELRS bind is unacknowledged and is not a config write");

    require(bind.write_uid(endpoint, ElrsBindTarget::both, {1, 2, 3, 4, 5, 6}),
            "ELRS direct UID queued for both");
    bind.service(TimestampUs{100});
    require(active.prepare_bind_frame() == 16 && active.frame[2] == 0x7C &&
                active.frame[3] == 0xEC && active.frame[6] == 7 && active.frame[8] == 0 &&
                active.frame[14] == 6,
            "ELRS UID write goes to RX first");
    active.bind_frame_sent(TimestampUs{100});
    bind.service(TimestampUs{1'000'099});
    require(active.bind_frame_size() == 0 && bind.status(ElrsBindTarget::rx) == ElrsBindStatus::sent &&
                bind.write_transmitted(ElrsBindTarget::rx) &&
                !bind.write_transmitted(ElrsBindTarget::tx),
            "ELRS receiver write is sent while TX waits for RX to apply it");
    bind.service(TimestampUs{1'000'100});
    require(active.prepare_bind_frame() == 16 && active.frame[3] == 0xEE,
            "ELRS UID write goes to TX second");
    active.bind_frame_sent(TimestampUs{1'000'100});
    bind.service(TimestampUs{2'000'100});
    require(active.prepare_bind_frame() == 10 && active.frame[3] == 0xEE,
            "ELRS checks TX UID after reboot");
    active.bind_frame_sent(TimestampUs{2'000'100});
    push_uid(other, 0xEE, TimestampUs{2'000'200});
    push_uid(active, 0xEC, TimestampUs{2'000'300});
    push_uid(active, 0xEE, TimestampUs{2'000'400}, true);
    require(!bind.uid(ElrsBindTarget::tx) && bind.busy(), "ELRS ignores wrong link, source and CRC");
    active.service(TimestampUs{2'010'400});
    push_uid(active, 0xEE, TimestampUs{2'010'500});
    constexpr std::array<std::uint8_t, 10> request{0xEE, 8, 0x7A, 0xEC, 0xEA, 0x30, 1, 0x2D, 0, 0xBE};
    require(bind.status(ElrsBindTarget::tx) == ElrsBindStatus::confirmed &&
                active.prepare_bind_frame() == request.size() &&
                std::equal(request.begin(), request.end(), active.frame.begin()),
            "ELRS reads RX UID after confirming TX");
    active.bind_frame_sent(TimestampUs{2'010'500});
    push_uid(active, 0xEC, TimestampUs{2'010'600});
    require(!bind.busy() && bind.status() == ElrsBindStatus::confirmed &&
                bind.uid(ElrsBindTarget::rx) == fw::ElrsBindTransport::Uid{1, 2, 3, 4, 5, 6} &&
                bind.write_transmitted(ElrsBindTarget::tx),
            "ELRS both targets confirmed");

    require(bind.write_phrase(endpoint, ElrsBindTarget::rx, "ab"), "ELRS phrase queued");
    constexpr std::array<std::uint8_t, 12> phrase{
        0xEE, 0x0A, 0x7C, 0xEC, 0xEA, 0x30, 3, 0x2D, 1, 0x61, 0x62, 3};
    require(active.prepare_bind_frame() == phrase.size() &&
                std::equal(phrase.begin(), phrase.end(), active.frame.begin()) &&
                !bind.write_transmitted(),
            "ELRS phrase sent verbatim without terminator");
    active.bind_frame_sent(TimestampUs{3'000'000});
    bind.service(TimestampUs{4'000'000});
    active.bind_frame_sent(TimestampUs{4'000'000});
    push_uid(active, 0xEC, TimestampUs{4'000'100});
    require(!bind.busy() && bind.status() == ElrsBindStatus::sent && bind.write_transmitted() &&
                bind.uid(ElrsBindTarget::rx).has_value(),
            "ELRS phrase readback exposes the UID without confirming the write");

    require(bind.write_phrase(endpoint, ElrsBindTarget::rx, "ab"), "ELRS second phrase queued");
    active.bind_frame_sent(TimestampUs{5'000'000});
    bind.service(TimestampUs{6'000'000});
    bind.service(TimestampUs{12'000'000});
    require(!bind.busy() && bind.status() == ElrsBindStatus::timeout &&
                bind.status(ElrsBindTarget::rx) == ElrsBindStatus::timeout &&
                bind.write_transmitted(),
            "ELRS write transmission survives readback timeout");

    require(bind.read_uid(endpoint, ElrsBindTarget::rx), "ELRS read queued for cancellation");
    bind.cancel();
    require(active.bind_frame_size() == 0 && bind.status() == ElrsBindStatus::cancelled &&
                !bind.write_transmitted(),
            "ELRS cancel suppresses queued traffic");
    require(bind.read_uid(endpoint, ElrsBindTarget::rx), "ELRS RX read queued");
    bind.service(TimestampUs{13'000'000});
    active.bind_frame_sent(TimestampUs{13'000'000});
    bind.service(TimestampUs{13'500'000});
    require(active.bind_frame_size() == request.size(), "ELRS retries missing UID reply");
    bind.service(TimestampUs{19'000'000});
    require(!bind.busy() && active.bind_frame_size() == 0 && bind.status() == ElrsBindStatus::timeout,
            "ELRS read retries stop at timeout");
}
#endif
} // namespace

int main() {
#if CORETX_ELRS_BIND_MANAGER
    native_elrs_bind_transport();
    native_elrs_bind_dashboard();
#endif
    four_link_menu();
    many_link_error_label();
    three_link_menu();
    two_link_menu_discovery_and_isolation();
    dashboard_prefetch_uses_the_configuration_cache();
    routed_write_refreshes_only_its_folder();
    compact_device_list();
    compact_folders_and_command();
    compact_parameter_rows();
    compact_lost_write_verification();
    dashboard_touch_rows_and_transactions();
    dashboard_header_and_help();
    dashboard_discovery();
    breadth_first_and_focus();
    chunk_integrity_and_errors();
    parameter_error_identification();
    large_folder_cache_and_scroll();
    expanded_cache_retains_parameters();
    revisiting_device_menus();
    write_verification_and_folder_refresh();
    deferred_write_verification_read();
    timeout_and_legacy();
    remote_retries();
    fixed_point_and_command();
    string_write_and_disconnected_edit();
    web_text_input();
    web_value_input();
    whole_percent_parameters();
    root_uses_selected_device_name();
    menu_titles_and_value_details();
    progressive_menu_and_editing();
    std::printf("CRSF configuration tests passed (client %zu bytes, compact %zu + %zu bytes)\n",
                sizeof(coretx::firmware::CrsfClient), sizeof(cfg::CompactClient),
                sizeof(coretx::firmware::CompactCrsfMenu));
}
