// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/input_storage.hpp"
#include "boards/common/model_storage.hpp"
#include "platform/stm32f072/hardware.hpp"
#include "coretx/radio/multiswitch.hpp"
#include "coretx/ui/detail/input_help_impl.hpp"
#include "coretx/ui/ui.hpp"
#include "platform/web/simulator.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>

namespace {
void require(bool condition, const char* description) {
    if (!condition) {
        std::fprintf(stderr, "%s (status %d: %s)\n", description, sim_status(), sim_error());
        std::exit(1);
    }
}
void settle() {
    for (int i{0}; i < 50; ++i) {
        sim_step(100);
    }
}

void whole_percent_input_help() {
    using namespace coretx;
    for (const auto field : {0, 1, 2}) {
        auto model = ui::simulator_model();
        model.outputs[0].minimum_permille = TravelPermille::constant<-995>();
        model.outputs[0].maximum_permille = TravelPermille::constant<995>();
        model.outputs[0].subtrim_permille = SubtrimPermille::constant<-15>();
        Controls controls{};
        ui::Interface editor{};
        editor.open(ui::Page::outputs);
        for (int i{0}; i < field; ++i) {
            editor.handle(ui::Key::right, model, controls);
        }
        const auto original = editor.field_value(model);
        const auto input = editor.value_input(model);
        require(input.decimals == 0 && input.unit == "%" && input.step == 1 &&
                    input.value == (field == 0   ? -100
                                    : field == 1 ? 100
                                                 : -2),
                "Output assistance exposes whole percentages with symmetric rounding");
        require(!editor.submit_value(model, input.value) &&
                    editor.field_value(model) == original && !editor.take_changed(),
                "Submitting a rounded legacy output preserves its exact stored value");
        require(!editor.submit_value(model, input.value + 1) &&
                    editor.field_value(model) == (input.value + 1) * 10 && editor.take_changed(),
                "Output assistance converts edited percentages back to native permille");
    }

    auto model = ui::simulator_model();
    model.outputs[0].minimum_permille = TravelPermille::constant<-995>();
    model.outputs[0].maximum_permille = TravelPermille::constant<-991>();
    ui::Interface editor{};
    editor.open(ui::Page::outputs);
    require(editor.submit_value(model, -99) &&
                model.outputs[0].minimum_permille.value() == -995 &&
                !editor.submit_value(model, -100) && !editor.take_changed(),
            "Whole-percent assistance preserves narrow fractional limits and rejects crossing");
}

std::uint32_t editor_token() {
    const std::string state{sim_editor_state()};
    const auto position = state.find("\"token\":");
    require(position != std::string::npos, "Editor state contains a draft token");
    return static_cast<std::uint32_t>(std::strtoul(state.c_str() + position + 8, nullptr, 10));
}

void model_editor_roundtrip() {
    namespace fw = coretx::firmware;
    auto memory = std::span{sim_eeprom(), fw::models::memory_size};
    std::array<std::uint8_t, fw::models::memory_size> original{};
    std::copy(memory.begin(), memory.end(), original.begin());
    require(sim_model_export() == 0, "Export baseline model for editor fixture");
    fw::models::Record record{};
    std::copy_n(sim_model_buffer(), record.size(), record.begin());
    fw::models::Data data{};
    fw::models::Info info{};
    require(fw::models::decode(record, 0, {0x12345678}, data, info) == 1,
            "Decode baseline editor model");
    data.model.outputs[0].minimum_permille = coretx::TravelPermille::constant<-995>();
    data.model.logical_switches[0].function = coretx::LogicalFunction::greater;
    data.model.logical_switches[0].threshold = 53;
    data.model.multiswitch[0].address = 7;
    require(
        data.model.multiswitch[0].controls[0].set_condition(
            {true, static_cast<std::uint8_t>(coretx::switch_count), coretx::SwitchPosition::up}),
        "Configure a logical-switch-controlled MultiSwitch preview");
    data.model.mixes[0].condition = {
        true, static_cast<std::uint8_t>(coretx::switch_count + coretx::logical_switch_count),
        coretx::SwitchPosition::up};
    require(fw::models::encode(data, 0, true, 500, record),
            "Encode legacy fractional editor values");
    std::copy(record.begin(), record.end(), memory.begin() + fw::models::base);
    sim_init();
    settle();
    std::array<std::uint8_t, fw::models::memory_size> before{};
    std::copy(memory.begin(), memory.end(), before.begin());
    require(sim_editor_begin() == 0, "Open independent native model draft");
    require(sim_editor_set(editor_token(), 2, 0, 0, -100) == 0 &&
                sim_editor_set(editor_token(), 3, 0, 3, 5) == 0 &&
                sim_editor_apply(editor_token()) == 0 &&
                std::equal(memory.begin(), memory.end(), before.begin()),
            "Unchanged whole-percent fields preserve exact legacy values without EEPROM writes");
    require(sim_editor_begin() == 0, "Reopen model draft");
    if constexpr (fw::features::crsf_cells) {
        require(sim_editor_set(editor_token(), 4, 0, 0, 3) == 0 &&
                    sim_editor_set(editor_token(), 4, 0, 1, 128) != 0 &&
                    sim_editor_set(editor_token(), 4, 0, 1, 7) == 0 &&
                    std::string{sim_editor_snapshot()}.find("\"source\":3,\"instance\":7") !=
                        std::string::npos,
                "RX voltage settings are editable and validate the Cells source ID");
    }
    const auto old_token = editor_token();
    require(sim_editor_set(old_token, 0, 0, 1, 50) == 0,
            "Change draft input weight through native UI metadata");
    sim_set_analog(0, 0);
    settle();
    require(sim_channels()[0] == 1024 &&
                std::string{sim_editor_state()}.find("\"channels\":[50,") != std::string::npos,
            "Native draft preview differs from unchanged live channels");
    require(sim_editor_set(editor_token(), 3, 0, 4, 1) == 0, "Invert a draft logical switch");
    settle();
    require(std::string{sim_editor_state()}.find("\"channels\":[0,") != std::string::npos &&
                sim_channels()[0] == 1024 && sim_editor_set(editor_token(), 3, 0, 4, 0) == 0,
            "Draft MultiSwitch conditions follow draft logic without changing live states");
    require(sim_editor_apply(old_token) != 0 &&
                sim_editor_set(editor_token(), 0, 0, 1, std::numeric_limits<double>::quiet_NaN()) !=
                    0 &&
                std::string{sim_editor_error()}.size() != 0,
            "Stale draft operations and invalid numbers are rejected explicitly");
    settle();
    require(std::equal(memory.begin(), memory.end(), before.begin()),
            "Editing a draft never writes or replaces the running model");
    require(sim_editor_apply(editor_token()) == 0 && sim_busy(),
            "Applying a valid draft starts native journaled storage");
    settle();
    require(sim_model_export() == 0, "Export committed editor model");
    std::copy_n(sim_model_buffer(), record.size(), record.begin());
    require(fw::models::decode(record, 0, {0x12345678}, data, info) == 1 &&
                data.model.inputs[0].weight_percent.value() == 50 &&
                data.model.outputs[0].minimum_permille.value() == -995 &&
                data.model.logical_switches[0].threshold == 53 &&
                (!fw::features::crsf_cells ||
                 (data.model.rx_voltage_source == coretx::RxVoltageSource::cells_minimum &&
                  data.model.rx_voltage_instance == 7)),
            "Editor commits its change while preserving unedited native precision");
    require(sim_editor_begin() == 0 && sim_editor_set(editor_token(), 0, 0, 1, 25) == 0,
            "Open another model draft");
    data.model.inputs[0].weight_percent = coretx::InputWeight::constant<73>();
    require(fw::models::encode(data, 0, true, 0, record), "Encode concurrent model change");
    std::copy(record.begin(), record.end(), sim_model_buffer());
    require(sim_model_import() == 0, "Model transfer can change the live model during a draft");
    settle();
    require(std::string{sim_editor_state()}.find("\"conflict\":1") != std::string::npos &&
                sim_editor_apply(editor_token()) != 0 && sim_editor_discard(editor_token()) == 0,
            "Concurrent model changes block draft overwrite until explicitly discarded");
    if constexpr (fw::features::tankmix) {
        data.model.mixes.clear();
        auto tank = data.model.tank;
        tank.enabled = true;
        require(static_cast<bool>(coretx::configure_tank(data.model, tank)),
                "Configure managed tank rows for the editor");
        require(fw::models::encode(data, 0, true, 0, record), "Encode tank editor fixture");
        std::copy(record.begin(), record.end(), sim_model_buffer());
        require(sim_model_import() == 0, "Import tank editor fixture");
        settle();
        require(sim_editor_begin() == 0 && sim_editor_set(editor_token(), 1, 0, 1, 25) != 0 &&
                    sim_editor_action(editor_token(), 1, 0, 1) != 0 &&
                    sim_editor_action(editor_token(), 1, 0, 2) != 0 &&
                    sim_editor_discard(editor_token()) == 0,
                "Managed tank rows cannot be edited, duplicated or deleted");
    }
    std::copy(original.begin(), original.end(), memory.begin());
    sim_init();
    settle();
    require(sim_editor_apply(old_token) != 0, "Restart invalidates previous model drafts");
}
} // namespace

int main() {
    whole_percent_input_help();
    namespace fw = coretx::firmware;
    auto memory = std::span{sim_eeprom(), fw::models::memory_size};
    std::fill(memory.begin(), memory.end(), std::uint8_t{0xFF});
    sim_init();
    require((sim_status() & 4) == 0, "No valid channels before storage preflight");
    settle();
    require((sim_status() & 7) == 7, "Factory model, calibration and inputs load");
    require(!sim_busy(), "Native journals reach idle");
    require(sim_output() == 0, "New sender starts RF OFF");
    model_editor_roundtrip();
    require(sim_model_slot() == 0 && sim_model_export() == 0,
            "Active model can be exported through the simulator bridge");
    fw::models::Record transfer{};
    std::copy_n(sim_model_buffer(), transfer.size(), transfer.begin());
    sim_model_buffer()[100] ^= 1;
    require(sim_model_import() != 0, "Corrupt incoming model is rejected");
    std::copy(transfer.begin(), transfer.end(), sim_model_buffer());
    require(sim_model_import() == 0 && sim_busy(), "Valid model import starts journaled write");
    settle();
    require(!sim_busy() && sim_model_export() == 0, "Imported model remains usable");
    require(std::any_of(sim_lcd(), sim_lcd() + 8192, [](auto v) { return v != 0; }),
            "Real application renders LCD");
    sim_set_analog(0, 0);
    sim_step(100);
    require(sim_channels()[0] == 1024, "Physical right stick uses calibration and reversal");
    sim_set_analog(0, 4095);
    sim_step(100);
    require(sim_channels()[0] == -1024, "Channels follow physical controls while RF OFF");
    sim_set_analog(0, 4096);
    sim_step(100);
    require(sim_channels()[0] == -1024, "Invalid ADC values cannot corrupt input");

    sim_set_analog(0, 2048);
    sim_trim(0, 1);
    sim_step(100);
    sim_trim(0, 0);
    settle();
    require(!sim_busy(), "Trim save reaches idle");
    const auto revision = sim_revision();
    std::array<std::uint8_t, fw::models::memory_size> snapshot{};
    std::copy(memory.begin(), memory.end(), snapshot.begin());
    sim_init();
    settle();
    require(std::equal(memory.begin(), memory.end(), snapshot.begin()),
            "Restart preserves exact native EEPROM image");
    require(sim_revision() == revision, "Restart does not rewrite current records");

    std::array<std::uint8_t, 8192> navigation_before{};
    std::copy_n(sim_lcd(), navigation_before.size(), navigation_before.begin());
    if constexpr (!fw::features::i6s) {
        sim_key(7, 1);
        sim_key(7, 0);
        sim_step(100);
        require(std::equal(navigation_before.begin(), navigation_before.end(), sim_lcd()),
                "i6X has no synthetic long-press button");
        sim_key(5, 1);
        sim_step(100);
        require(std::equal(navigation_before.begin(), navigation_before.end(), sim_lcd()),
                "i6X OK waits for release or a real long press");
        for (int i{0}; i < 7; ++i) {
            sim_step(100);
        }
        sim_step(100);
        require(!std::equal(navigation_before.begin(), navigation_before.end(), sim_lcd()),
                "Holding real i6X OK opens the menu after 800 ms");
        std::copy_n(sim_lcd(), navigation_before.size(), navigation_before.begin());
        sim_key(5, 0);
        sim_step(100);
        require(std::equal(navigation_before.begin(), navigation_before.end(), sim_lcd()),
                "Releasing long OK does not also select the first menu item");
        sim_key(6, 1);
        sim_step(100);
        require(std::equal(navigation_before.begin(), navigation_before.end(), sim_lcd()),
                "i6X Back waits for release");
        sim_key(6, 0);
        sim_step(100);
        require(!std::equal(navigation_before.begin(), navigation_before.end(), sim_lcd()),
                "Releasing real i6X Back closes the menu");
    } else {
        sim_key(7, 1);
        sim_key(7, 0);
        sim_step(100);
        require(std::equal(navigation_before.begin(), navigation_before.end(), sim_lcd()),
                "i6S cannot bypass LCD touch through synthetic sender keys");
    }

    fw::models::Record record{};
    fw::models::Data data{};
    fw::models::Info info{};
    std::copy_n(memory.begin() + fw::models::base, record.size(), record.begin());
    require(fw::models::decode(record, 0, {0x12345678}, data, info) == 1,
            "Browser image uses native model records");
    data.model.mixes.resize<7>();
    data.model.mixes[4].destination = 4;
    data.model.mixes[4].source = {coretx::SourceKind::switch_position, 0, false};
    data.model.mixes[5].destination = 5;
    data.model.mixes[5].source = {coretx::SourceKind::analog, 4, false};
    data.model.outputs[5].reversed = true;
    data.model.mixes[6].destination = 6;
    data.model.mixes[6].source = {coretx::SourceKind::switch_position, 16, false};
    require(fw::models::encode(data, 0, true, 100, record), "Encode imported model");
    std::copy(record.begin(), record.end(), memory.begin() + fw::models::base);
    sim_init();
    settle();
    sim_set_switch(0, 0);
    sim_set_analog(4, 0);
    sim_step(100);
    require(sim_channels()[4] == -1024, "Stock switch passes through real input decoding");
    require(sim_channels()[5] == 1024, "Pot passes through output reversal");
    sim_set_switch(0, 2);
    sim_set_analog(4, 4095);
    sim_step(100);
    require(sim_channels()[4] == 1024, "Switch release and positions reach channel bars");
    require(sim_channels()[5] == -1024, "Output bars represent final channels, not mixer sums");
    if constexpr (fw::features::extended_inputs) {
        // The last additional input (VRF on i6X, VRG on i6S) is reachable from the browser.
        const auto auxiliary = 6 + fw::input_profile.extra_adc_count() - 1;
        coretx::InputSetup setup{fw::stm32f072::Hardware::sb_three_position};
        setup.extra_analog = true;
        setup.modes[auxiliary] = coretx::InputMode::pot;
        if constexpr (fw::features::crsf) {
            setup.crsf_baud = static_cast<std::uint8_t>(fw::crsf_default_baudrate_index);
        }
        const auto inputs = fw::input_storage::encode(setup, 1);
        std::copy(inputs.begin(), inputs.end(), memory.begin() + fw::input_storage::base_address);
        data.model.mixes[6].source = {
            coretx::SourceKind::analog,
            static_cast<std::uint8_t>(coretx::auxiliary_analog_indices[auxiliary]), false};
        require(fw::models::encode(data, 0, true, 101, record), "Encode extra input model");
        std::copy(record.begin(), record.end(), memory.begin() + fw::models::base);
        sim_init();
        settle();
        require(sim_analog_count() == static_cast<int>(6 + fw::input_profile.extra_adc_count()),
                "Browser exposes all additional analog inputs");
        sim_set_analog(sim_analog_count() - 1, 0);
        sim_step(100);
        require(sim_channels()[6] == -1024, "Last additional input reaches the mixer");
        sim_set_analog(sim_analog_count() - 1, 4095);
        sim_step(100);
        require(sim_channels()[6] == 1024, "Additional input follows the browser value");
        require(sim_digital_inputs() == 0, "Digital extensions are off by default");
        setup.set_digital_mode(0, coretx::DigitalInputMode::three_position);
        const auto digital = fw::input_storage::encode(setup, 2);
        std::copy(digital.begin(), digital.end(), memory.begin() + fw::input_storage::base_address);
        data.model.mixes[6].source = {coretx::SourceKind::switch_position, 11, false};
        require(fw::models::encode(data, 0, true, 102, record), "Encode digital input model");
        std::copy(record.begin(), record.end(), memory.begin() + fw::models::base);
        sim_init();
        settle();
        require(sim_digital_inputs() == 2, "Browser sees the enabled three-position extension");
        sim_step(100);
        require(sim_channels()[6] == 0, "Open three-position contacts are the middle position");
        sim_set_switch(4, 2);
        sim_step(100);
        require(sim_channels()[6] == -1024, "First contact is the up position");
        sim_set_switch(4, 0);
        sim_set_switch(5, 2);
        sim_step(100);
        require(sim_channels()[6] == 1024, "Second contact is the down position");
        sim_set_switch(5, 0);
        data.model.mixes[6].source = {coretx::SourceKind::switch_position, 16, false};
        require(fw::models::encode(data, 0, true, 103, record), "Restore model");
        std::copy(record.begin(), record.end(), memory.begin() + fw::models::base);
        sim_init();
        settle();
    }
    if constexpr (fw::features::i6s) {
        sim_set_switch(14, 2);
        sim_step(100);
        require(sim_channels()[6] == 1024, "i6S rear switch uses real SE source");
        sim_set_switch(14, 0);
        sim_step(100);
        require(sim_channels()[6] == -1024, "i6S rear switch releases correctly");
        std::array<std::uint8_t, 8192> before{};
        std::copy_n(sim_lcd(), before.size(), before.begin());
        sim_touch(64, 40, 1);
        for (int i{0}; i < 10; ++i) {
            sim_step(100);
        }
        sim_touch(64, 40, 0);
        sim_step(100);
        require(!std::equal(before.begin(), before.end(), sim_lcd()),
                "Touch polling preserves long press to open real sender menu");
        sim_touch(96, 55, 1);
        sim_step(100);
        sim_touch(96, 55, 0);
        sim_step(100);
    }

    if constexpr (fw::features::crsf) {
        require(sim_crsf_connect(400'000) == 0, "Web Serial accepts a supported baudrate");
        require(sim_crsf_transmit(1) == 0, "Connecting a port does not enable RF output");
        require(sim_crsf_connect(-1) == -1, "Reject invalid serial baudrate");
        require(sim_crsf_receive(65) == -1, "Reject oversized serial input");
        data.radio.output = fw::RadioOutput::external;
        data.hardware_revision = 0;
        if constexpr (fw::features::multiswitch) {
            data.model.multiswitch[0].address = 7;
        }
        require(fw::models::encode(data, 0, true, 500, record), "Encode external CRSF model");
        std::copy(record.begin(), record.end(), memory.begin() + fw::models::base);
        sim_init();
        settle();
        require(sim_output() == 2, "Native model selects the external RF module");
        require(sim_crsf_transmit(1) == 0, "Simulator restart disconnects serial transport");
        require(sim_crsf_connect(115'200) == 0, "Serial baudrate is independent of model settings");
        const auto size = sim_crsf_transmit(1);
        coretx::crsf::Channels values{};
        std::copy_n(sim_channels(), values.size(), values.begin());
        const auto expected = coretx::crsf::encode(values);
        require(size == static_cast<int>(expected.size()) &&
                    std::equal(expected.begin(), expected.end(), sim_crsf_buffer()),
                "Serial channel frames use final native mixer outputs and real CRSF encoding");
        if constexpr (fw::features::multiswitch) {
            const auto auxiliary = coretx::multiswitch::encode(7, 0);
            require(sim_crsf_transmit(0) == static_cast<int>(auxiliary.size()) &&
                        std::equal(auxiliary.begin(), auxiliary.end(), sim_crsf_buffer()),
                    "Serial auxiliary slots transmit the native MultiSwitch state");
        }
        std::array<std::uint8_t, 14> link{coretx::crsf::CRSF_ADDRESS_RADIO_TRANSMITTER,
                                          12,
                                          coretx::crsf::CRSF_FRAMETYPE_LINK_STATISTICS,
                                          40,
                                          42,
                                          99,
                                          5,
                                          0,
                                          0,
                                          0,
                                          0,
                                          0,
                                          0};
        link.back() = coretx::crsf::crc8(std::span{link}.subspan(2, link.size() - 3));
        std::copy_n(link.begin(), 5, sim_crsf_buffer());
        require(sim_crsf_receive(5) == 0 && sim_crsf_received_frames() == 0,
                "Serial RX accepts partial CRSF frames");
        std::copy(link.begin() + 5, link.end(), sim_crsf_buffer());
        require(sim_crsf_receive(static_cast<int>(link.size() - 5)) == 0 &&
                    sim_crsf_received_frames() == 1,
                "Serial RX feeds the real native telemetry decoder");
        sim_crsf_web_config(1);
        require(sim_crsf_transmit(1) == size &&
                    std::equal(expected.begin(), expected.end(), sim_crsf_buffer()),
                "Web configuration ownership preserves the native mixer output");
        std::copy(link.begin(), link.end(), sim_crsf_buffer());
        require(sim_crsf_receive(static_cast<int>(link.size())) == 0 &&
                    sim_crsf_received_frames() == 2,
                "Web configuration ownership preserves the native telemetry decoder");
        sim_crsf_web_config(0);
        link.back() ^= 1;
        std::copy(link.begin(), link.end(), sim_crsf_buffer());
        require(sim_crsf_receive(static_cast<int>(link.size())) == 0 &&
                    sim_crsf_receive_errors() != 0,
                "Serial CRC errors remain visible");
        require(sim_crsf_connect(0) == 0 && sim_crsf_transmit(1) == 0,
                "Disconnect immediately stops channel transmission");
        require(sim_crsf_received_frames() == 0 && sim_crsf_receive_errors() == 0,
                "Disconnect resets serial frame and error counters");
        require(sim_crsf_connect(115'200) == 0 && sim_crsf_received_frames() == 0 &&
                    sim_crsf_receive_errors() == 0,
                "A new serial session starts with zero counters");
        link.back() ^= 1;
        std::copy(link.begin(), link.end(), sim_crsf_buffer());
        require(sim_crsf_receive(static_cast<int>(link.size())) == 0 &&
                    sim_crsf_received_frames() == 1 && sim_crsf_receive_errors() == 0,
                "Serial counters count only frames from the new session");

        data.model.elrs_arming = {true, coretx::Condition{true, 0, coretx::SwitchPosition::down}};
        require(fw::models::encode(data, 0, true, 501, record), "Encode switch arming model");
        std::copy(record.begin(), record.end(), memory.begin() + fw::models::base);
        sim_init();
        sim_set_switch(0, 0);
        settle();
        require(sim_crsf_connect(115'200) == 0, "Reconnect Web Serial for switch arming");
        for (const auto& [position, armed] : {std::pair{0, false}, std::pair{2, true},
                                              std::pair{0, false}}) {
            sim_set_switch(0, position);
            sim_step(100);
            std::copy_n(sim_channels(), values.size(), values.begin());
            const auto packet = coretx::crsf::encode(values, armed);
            const auto sent = sim_crsf_transmit(1);
            require(sent == static_cast<int>(packet.size) &&
                        std::equal(packet.bytes().begin(), packet.bytes().end(), sim_crsf_buffer()),
                    "Web Serial sends the current ELRS switch status and CRC");
        }
    }

    // Unknown model versions must enter the real recovery dialog without touching the image.
    for (std::size_t bank{0}; bank < 2; ++bank) {
        const auto start = fw::models::base + bank * fw::models::record_size;
        if (memory[start] != 'M') {
            continue;
        }
        memory[start + 4] = fw::models::format_version + 1;
        const auto checksum = coretx::storage::crc32(
            std::span<const std::uint8_t>{memory.subspan(start, fw::models::record_size - 4)});
        for (std::size_t i{0}; i < 4; ++i) {
            memory[start + fw::models::record_size - 4 + i] =
                static_cast<std::uint8_t>(checksum >> (8 * i));
        }
    }
    std::copy(memory.begin(), memory.end(), snapshot.begin());
    sim_init();
    settle();
    require((sim_status() & 16) != 0, "Unsupported model invokes firmware recovery");
    require((sim_status() & 4) == 0, "Recovery invalidates channel outputs");
    require(std::equal(memory.begin(), memory.end(), snapshot.begin()),
            "Unsupported import is never silently overwritten");
    if constexpr (fw::features::i6s) {
        sim_touch(32, 55, 1);
        sim_step(100);
        sim_touch(32, 55, -1);
        sim_step(100);
        require((sim_status() & 32) == 0, "Cancelled touch cannot activate a recovery action");
        sim_touch(32, 55, 1);
        sim_touch(32, 55, 0);
        sim_step(100);
        require((sim_status() & 32) != 0, "A subsequent intentional recovery tap still works");
    }
    std::puts("Browser simulator engine tests passed");
}
