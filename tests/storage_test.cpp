// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/i6s/workload.hpp"
#include "boards/common/elrs_bind_history.hpp"
#include "coretx/storage/storage.hpp"

#include <cstdio>
#include <cstdlib>
#include <utility>

namespace {

namespace store = coretx::storage;

void check(const bool passed, const char* const expression, const int line) {
    if (!passed) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
        std::exit(EXIT_FAILURE);
    }
}
#define CHECK(expression) check(static_cast<bool>(expression), #expression, __LINE__)

struct BindMemory {
    inline static constexpr std::size_t page_size = 64, capacity = 16'384;
    inline static std::array<std::uint8_t, capacity> bytes{};
    inline static int writes_left = -1;
    inline static std::size_t tear{};
    static void select(std::uint8_t) {}
    static void service(coretx::TimestampUs) {}
    static bool busy() { return false; }
    static coretx::firmware::I2cError error() { return {}; }
    static bool read(const std::uint16_t address, std::span<std::uint8_t> out) {
        std::copy_n(bytes.begin() + address, out.size(), out.begin());
        return true;
    }
    static bool write(const std::uint16_t address, std::span<const std::uint8_t> in) {
        if (writes_left == 0) {
            std::copy_n(in.begin(), std::min(tear, in.size()), bytes.begin() + address);
            return false;
        }
        if (writes_left > 0) {
            --writes_left;
        }
        std::ranges::copy(in, bytes.begin() + address);
        return true;
    }
};
using BindHistory = coretx::firmware::ElrsBindHistory<BindMemory>;

void run_bind_history(BindHistory& history) {
    const coretx::firmware::StorageProbeResult found{
        coretx::firmware::StorageProbeState::found, {}, 1};
    for (unsigned i = 0; i < 40; ++i) {
        history.service({}, found);
        if (!history.busy()) {
            return;
        }
    }
    CHECK(!history.busy());
}

void expect_bind_history(BindHistory& history, const std::uint8_t index,
                         const std::string_view text) {
    std::array<char, BindHistory::max_length + 1> out{};
    if (!history.read(index, out)) {
        CHECK(history.busy());
        CHECK(!history.owns_memory());
        run_bind_history(history);
        CHECK(history.read(index, out));
    }
    CHECK(std::string_view(out.data()) == text);
}

void bind_history() {
    BindMemory::bytes.fill(0xFF);
    BindHistory history{};
    CHECK(!history.busy());
    run_bind_history(history);
    CHECK(!history.error() && history.count() == 0);
    constexpr std::string_view longest{"1234567890123456789012345678901234567890123456789012"};
    CHECK(!history.add(""));
    CHECK(!history.add("12345678901234567890123456789012345678901234567890123"));
    CHECK(history.add("UID: 1,2,3,4,5,6"));
    run_bind_history(history);
    auto transient = std::to_array("phrase");
    CHECK(history.add(transient.data()));
    transient.fill('x');
    run_bind_history(history);
    expect_bind_history(history, 0, "phrase");
    CHECK(history.add(longest));
    run_bind_history(history);
    CHECK(history.add("UID: 1,2,3,4,5,6"));
    run_bind_history(history);
    CHECK(history.count() == 3);
    expect_bind_history(history, 0, "UID: 1,2,3,4,5,6");
    expect_bind_history(history, 1, longest);
    expect_bind_history(history, 2, "phrase");

    const auto committed = BindMemory::bytes;
    for (const auto successful_writes : {0, 1}) {
        for (std::size_t prefix = 0; prefix < 13; ++prefix) {
            BindMemory::bytes = committed;
            BindMemory::writes_left = successful_writes;
            BindMemory::tear = prefix;
            BindHistory writer{};
            run_bind_history(writer);
            CHECK(writer.add("interrupted"));
            run_bind_history(writer);
            CHECK(writer.error());
            BindHistory restart{};
            run_bind_history(restart);
            CHECK(restart.count() == 3);
            expect_bind_history(restart, 0, "UID: 1,2,3,4,5,6");
            expect_bind_history(restart, 1, longest);
            expect_bind_history(restart, 2, "phrase");
        }
    }
    BindMemory::bytes = committed;
    BindMemory::writes_left = -1;

    BindHistory edited{};
    run_bind_history(edited);
    BindMemory::writes_left = 1;
    CHECK(edited.replace(1, "replacement"));
    run_bind_history(edited);
    CHECK(edited.error());
    BindMemory::writes_left = -1;
    BindHistory recovered{};
    run_bind_history(recovered);
    expect_bind_history(recovered, 1, longest);
    CHECK(recovered.replace(1, "phrase"));
    run_bind_history(recovered);
    CHECK(recovered.count() == 2);
    expect_bind_history(recovered, 0, "phrase");
    expect_bind_history(recovered, 1, "UID: 1,2,3,4,5,6");

    BindMemory::bytes = committed;
    BindHistory restart{};
    run_bind_history(restart);
    CHECK(restart.add("new"));
    run_bind_history(restart);
    expect_bind_history(restart, 2, longest);
    CHECK(restart.remove(1));
    run_bind_history(restart);
    expect_bind_history(restart, 1, longest);
    CHECK(restart.clear());
    run_bind_history(restart);
    BindHistory cleared{};
    run_bind_history(cleared);
    CHECK(cleared.count() == 0);
}

constexpr store::State fixture() {
    store::State state{};
    state.model = coretx::firmware::maximum_model();
    state.model.crsf_dashboard = true;
    state.setup.calibration.fill({10, 2000, 65000});
    state.setup.calibration[0] = {0, 1, 65535};
    state.setup.mapping[0] = {7, true};
    state.model.inputs[0].weight_percent = coretx::InputWeight::constant<-100>();
    state.model.inputs[0].offset_percent = coretx::InputOffset::constant<100>();
    state.model.inputs[0].expo_percent = coretx::ExpoPercent::constant<-100>();
    state.model.inputs[1].condition = {false, 3, coretx::SwitchPosition::down, true};
    state.model.mixes[0].source.inverted = true;
    state.model.mixes[0].carry_trim = false;
    state.model.mixes[0].weight_percent = coretx::MixWeight::constant<-500>();
    state.model.mixes[0].offset_percent = coretx::MixOffset::constant<500>();
    state.model.trims = {coretx::TrimSteps::constant<-127>(), coretx::TrimSteps::constant<127>(),
                         coretx::TrimSteps::constant<-37>(), coretx::TrimSteps::constant<42>()};
    state.model.trim_switches = 0b1010;
    state.model.inputs[1].source = {coretx::SourceKind::switch_position, 19, false};
    state.model.outputs[0] = {coretx::TravelPermille::constant<-1500>(),
                              coretx::TravelPermille::constant<1500>(),
                              coretx::SubtrimPermille::constant<-1000>(), true};
    for (std::size_t i{0}; i < state.model.multiswitch.size(); ++i) {
        auto& page = state.model.multiswitch[i];
        page.address = static_cast<std::int16_t>(i == 3 ? 255 : i);
        page.momentary = static_cast<std::uint8_t>(1U << i);
        for (auto& label : page.labels) {
            label = {'L', 'I', 'G', 'H', 'T', 'S'};
        }
    }
    auto& control = state.model.multiswitch[3].controls[7];
    control.set_address(127);
    control.set_output(0);
    control.set_condition({true, 15, coretx::SwitchPosition::pos6, true});
    return state;
}

constexpr void reseal(store::Record& record) {
    store::detail::Writer checksum{std::span{record}.subspan(12, 4)};
    checksum.word(store::detail::record_crc(record));
}

constexpr bool packed_field_boundaries() {
    std::array<std::uint8_t, 5> bytes{};
    store::detail::Writer out{bytes};
    store::detail::PackedFields packed{out, bytes.size()};
    const std::uint32_t value = 0xFFFFFFFFU;
    const std::uint8_t tail = 0x55;
    packed.field(32, value);
    packed.field(7, tail);
    if (!packed.finish() || bytes != std::array<std::uint8_t, 5>{255, 255, 255, 255, tail}) {
        return false;
    }
    store::detail::Reader in{bytes};
    store::detail::PackedFields unpacked{in, bytes.size()};
    std::uint32_t restored{};
    std::uint8_t restored_tail{};
    unpacked.field(32, restored);
    unpacked.field(7, restored_tail);
    if (!unpacked.finish() || restored != value || restored_tail != tail) {
        return false;
    }
    for (const std::int64_t invalid : {std::int64_t{-1}, std::int64_t{1} << 32}) {
        store::detail::Writer rejected_out{bytes};
        store::detail::PackedFields rejected{rejected_out, 4};
        rejected.field(32, invalid);
        if (rejected.finish()) {
            return false;
        }
    }
    return true;
}
static_assert(packed_field_boundaries());

constexpr bool roundtrip() {
    auto original = fixture();
    for (std::size_t i{0}; i < original.model.multiswitch.size(); ++i) {
        original.model.multiswitch[i].layout = static_cast<coretx::MultiSwitchLayout>(i % 3);
    }
    original.model.multiswitch[2].address = -1;
    namespace tm = coretx::telemetry;
    original.model.telemetry_dashboard.enabled = true;
    for (std::size_t i = 0; i < original.model.telemetry_dashboard.pins.size(); ++i) {
        original.model.telemetry_dashboard.pins[i] =
            tm::sensor_id({tm::Source::crsf, tm::Quantity::consumption, static_cast<std::uint8_t>(i)});
    }
    store::Record record{};
    if (!store::encode(original, 0x12345678, record) || (record[0] != 'R') || (record[1] != 'C') ||
        (record[2] != 'C') || (record[3] != 'S') || (record[4] != store::format_version) ||
        (record[5] != 0) || (record[6] != 108) || (record[7] != 3) || (record[8] != 0x78) ||
        (record[9] != 0x56) || (record[10] != 0x34) || (record[11] != 0x12) || (record[20] != 1) ||
        (record[22] != 0xFF) || (record[23] != 0xFF) || (record[66] != 7) || (record[67] != 1)) {
        return false;
    }
    store::State restored{};
    const auto decoded = store::decode(record, restored);
    store::Record encoded_again{};
    if (!decoded || (decoded.generation != 0x12345678) ||
        !store::encode(restored, decoded.generation, encoded_again) || (encoded_again != record) ||
        (restored.model.inputs[1].condition.index() != 3) ||
        (restored.model.inputs[1].condition.position() != coretx::SwitchPosition::down) ||
        !restored.model.inputs[1].condition.inverted() ||
        (restored.model.multiswitch != original.model.multiswitch) ||
        (restored.model.telemetry_dashboard != original.model.telemetry_dashboard) ||
        !restored.model.crsf_dashboard) {
        return false;
    }
    store::State scratch{};
    const auto selected = store::select_into(record, record, scratch);
    if (!selected || (selected.generation != decoded.generation) ||
        !store::encode(scratch, selected.generation, encoded_again) || (encoded_again != record)) {
        return false;
    }
    const auto controls = coretx::firmware::synthetic_controls(1234);
    const auto before = coretx::evaluate(original.model, controls);
    const auto after = coretx::evaluate(restored.model, controls);
    return before && after && (before.frame.inputs == after.frame.inputs) &&
           (before.frame.mixes == after.frame.mixes) &&
           (before.frame.channels == after.frame.channels);
}

constexpr bool malformed_fields(const std::size_t first = 0, const std::size_t last = 9) {
    const auto original = fixture();
    store::Record good{};
    if (!store::encode(original, 7, good)) {
        return false;
    }
    struct Mutation {
        std::size_t offset;
        std::uint8_t value;
        store::Error expected;
    };
    constexpr std::array mutations{
        Mutation{16, 255, store::Error::field},   Mutation{20, 0, store::Error::setup},
        Mutation{66, 8, store::Error::setup},     Mutation{900, 0, store::Error::length},
        Mutation{418, 17, store::Error::model},   Mutation{426, 11, store::Error::field},
        Mutation{428, 0xE0, store::Error::field}, Mutation{483, 8, store::Error::field},
        Mutation{485, 1, store::Error::model}};
    for (auto i{first}; i < last; ++i) {
        const auto& mutation = mutations[i];
        auto damaged = good;
        damaged[mutation.offset] = mutation.value;
        reseal(damaged);
        auto destination = original;
        const auto decoded = store::decode(damaged, destination);
        store::Record unchanged{};
        if (decoded || (decoded.status.code != mutation.expected) ||
            !store::encode(destination, 7, unchanged) || (unchanged != good)) {
            return false;
        }
    }
    auto invalid = original;
    invalid.model.inputs[0].condition.set_index(255);
    auto unchanged = good;
    return !store::encode(invalid, 8, unchanged) && (unchanged == good);
}

constexpr bool malformed_dense_fields() {
    const auto original = fixture();
    store::Record good{};
    if (!store::encode(original, 7, good)) {
        return false;
    }
    struct Mutation {
        std::size_t offset;
        std::size_t bytes;
        unsigned shift;
        unsigned width;
        std::uint64_t value;
        store::Error error;
    };
    constexpr std::array mutations{Mutation{82, 7, 51, 1, 1, store::Error::field},
                                   Mutation{82, 7, 27, 8, 201, store::Error::field},
                                   Mutation{82, 7, 12, 9, 509, store::Error::model},
                                   // First unused condition code after M48 down.
                                   Mutation{82, 7, 12, 9, 260, store::Error::model},
                                   Mutation{194, 6, 46, 1, 1, store::Error::field},
                                   Mutation{194, 6, 23, 2, 3, store::Error::model},
                                   Mutation{338, 5, 36, 1, 1, store::Error::field},
                                   Mutation{338, 5, 0, 12, 3001, store::Error::field},
                                   Mutation{780, 3, 15, 1, 1, store::Error::model},
                                   Mutation{780, 3, 0, 5, 28, store::Error::model},
                                   Mutation{780, 3, 12, 1, 0, store::Error::model}};
    for (const auto& mutation : mutations) {
        auto damaged = good;
        std::uint64_t word{};
        for (std::size_t i{0}; i < mutation.bytes; ++i) {
            word |= std::uint64_t{damaged[mutation.offset + i]} << (i * 8);
        }
        const auto mask = ((std::uint64_t{1} << mutation.width) - 1) << mutation.shift;
        word = (word & ~mask) | (mutation.value << mutation.shift);
        for (std::size_t i{0}; i < mutation.bytes; ++i) {
            damaged[mutation.offset + i] = static_cast<std::uint8_t>(word >> (i * 8));
        }
        reseal(damaged);
        auto destination = original;
        const auto result = store::decode(damaged, destination);
        store::Record unchanged{};
        if (result || (result.status.code != mutation.error) ||
            !store::encode(destination, 7, unchanged) || (unchanged != good)) {
            return false;
        }
    }
    return true;
}

constexpr bool generation_selection() {
    const auto state = fixture();
    store::Record first{};
    store::Record second{};
    if (!store::encode(state, 0xFFFFFFFFU, first) || !store::encode(state, 0, second)) {
        return false;
    }
    auto selected = store::select(first, second);
    if (!selected || (selected.slot != 1) || (selected.generation != 0)) {
        return false;
    }
    selected = store::select(second, first);
    if (!selected || (selected.slot != 0)) {
        return false;
    }
    selected = store::select(first, first);
    if (!selected || (selected.slot != 0)) {
        return false;
    }
    auto other = state;
    other.model.outputs[0].reversed = false;
    if (!store::encode(other, 0xFFFFFFFFU, second) ||
        (store::select(first, second).status.code != store::Error::generation)) {
        return false;
    }
    if (!store::encode(state, 0x7FFFFFFFU, second)) {
        return false;
    }
    return store::select(first, second).status.code == store::Error::generation;
}

constexpr bool recovery_and_versions() {
    const auto state = fixture();
    store::State scratch{};
    store::Record first{};
    store::Record second{};
    if (!store::encode(state, 10, first) || !store::encode(state, 11, second)) {
        return false;
    }
    second[100] ^= 1;
    const auto recovered = store::select(first, second);
    if (!recovered || (recovered.slot != 0) ||
        (recovered.slots[1].code != store::Error::checksum)) {
        return false;
    }
    first[4] = store::format_version + 1;
    reseal(first);
    if ((store::select(first, second).status.code != store::Error::version) ||
        (store::select_into(first, second, scratch).status.code != store::Error::version)) {
        return false;
    }
    first.fill(0xFF);
    second.fill(0xFF);
    if ((store::select(first, second).status.code != store::Error::empty) ||
        (store::select_into(first, second, scratch).status.code != store::Error::empty)) {
        return false;
    }
    first[0] = 0;
    return (store::select(first, second).status.code == store::Error::no_valid_slot) &&
           (store::select_into(first, second, scratch).status.code == store::Error::no_valid_slot);
}

static_assert(store::crc32(std::array<std::uint8_t, 9>{'1', '2', '3', '4', '5', '6', '7', '8',
                                                       '9'}) == 0xCBF43926U);
static_assert(roundtrip());
static_assert(malformed_fields(0, 3));
static_assert(malformed_fields(3, 6));
static_assert(malformed_fields(6, 9));
static_assert(malformed_dense_fields());
static_assert(generation_selection());
static_assert(recovery_and_versions());

constexpr bool snapshot_extensions() {
    auto state = fixture();
    state.model.elrs_bind_dashboard = true;
    state.model.dashboard_channels = {16, 0, 8, 0, 3, 2, 1, 15};
    for (auto& line : state.model.logical_switches) {
        line.function = coretx::LogicalFunction::less_equal;
        line.a = 31;
        line.threshold = -1024;
        line.inverted_a = line.inverted = true;
    }
    state.model.multiswitch[3].address = 255;
    state.model.multiswitch[3].momentary = 0x81;
    state.model.multiswitch[3].labels[7] = {'H', 'O', 'R', 'N'};
    store::Record record{}, again{};
    store::State restored{};
    return store::encode(state, 4, record) && store::decode(record, restored) &&
           store::encode(restored, 4, again) && (record == again) &&
           restored.model.elrs_bind_dashboard &&
           (restored.model.dashboard_channels == state.model.dashboard_channels) &&
           (restored.model.logical_switches[7].threshold == -1024) &&
           restored.model.logical_switches[7].inverted &&
           (restored.model.multiswitch == state.model.multiswitch);
}

static_assert(snapshot_extensions());

constexpr bool same(const coretx::Condition& a, const coretx::Condition& b) {
    return (a.enabled() == b.enabled()) && (a.index() == b.index()) &&
           (a.position() == b.position()) && (a.inverted() == b.inverted());
}

constexpr bool multiswitch_switch_storage() {
    namespace detail = store::detail;
    for (std::uint8_t index{0}; index < coretx::condition_count; ++index) {
        for (int position{-1}; position <= static_cast<int>(coretx::SwitchPosition::pos6);
             ++position) {
            const coretx::Condition condition{true, index,
                                              static_cast<coretx::SwitchPosition>(position), true};
            const auto code = detail::condition_code(condition);
            coretx::Condition decoded{};
            if (!coretx::detail::valid_condition(condition)) {
                if (code < (1U << detail::packed_model::condition_code_bits)) {
                    return false;
                }
                continue;
            }
            decoded.set_enabled(true);
            decoded.set_inverted(true);
            detail::decode_condition(code, decoded);
            if (!same(decoded, condition)) {
                return false;
            }
        }
    }
    auto state = fixture();
    constexpr auto m48 = static_cast<std::uint8_t>(coretx::condition_count - 1);
    state.model.inputs[0].source = {coretx::SourceKind::switch_position, m48, true};
    state.model.inputs[0].condition = {true, coretx::multiswitch_switch_base,
                                       coretx::SwitchPosition::down, false};
    state.model.mixes[0].condition = {true, m48, coretx::SwitchPosition::up, true};
    store::Record record{}, again{};
    store::State restored{};
    if (!store::encode(state, 5, record) || !store::decode(record, restored) ||
        !store::encode(restored, 5, again) || (record != again) ||
        (restored.model.inputs[0].source.kind != coretx::SourceKind::switch_position) ||
        (restored.model.inputs[0].source.index != m48) ||
        !restored.model.inputs[0].source.inverted ||
        !same(restored.model.inputs[0].condition, state.model.inputs[0].condition) ||
        !same(restored.model.mixes[0].condition, state.model.mixes[0].condition)) {
        return false;
    }
    // Formats before 11 cannot represent M switches.
    std::array<std::uint8_t, store::slot_size> buffer{};
    detail::Writer old{buffer};
    const detail::StateView<const coretx::Model, const coretx::ControlSetup> view{state.model,
                                                                                  state.setup};
    return !detail::transfer(old, view, true, true, true, true, false);
}
static_assert(multiswitch_switch_storage());

constexpr bool obsolete_formats_are_rejected() {
    const auto original = fixture();
    store::Record current{};
    if (!store::encode(original, 7, current)) {
        return false;
    }
    for (std::uint8_t version{1}; version < store::oldest_format_version; ++version) {
        auto obsolete = current;
        obsolete[4] = version;
        reseal(obsolete);
        auto destination = original;
        const auto result = store::decode(obsolete, destination);
        store::Record unchanged{};
        const auto selected = store::select(obsolete, current);
        if (result || (result.status.code != store::Error::obsolete) ||
            !store::encode(destination, 7, unchanged) || (unchanged != current) || !selected ||
            (selected.slot != 1) ||
            (store::select(obsolete, obsolete).status.code != store::Error::no_valid_slot)) {
            return false;
        }
    }
    return true;
}
static_assert(obsolete_formats_are_rejected());

constexpr bool sound_options() {
    auto state = fixture();
    store::Record record{}, upgraded{};
    store::State restored{};
    for (const bool enabled : {false, true}) {
        state.model.multiswitch_beep = enabled;
        if (!store::encode(state, 7, record) || !store::decode(record, restored) ||
            (restored.model.multiswitch_beep != enabled) || !store::encode(restored, 7, upgraded) ||
            (upgraded != record)) {
            return false;
        }
        // Recreate the prior payload, which has no curve extension.
        const store::detail::StateView<const coretx::Model, const coretx::ControlSetup> old{
            state.model, state.setup};
        record.fill(0xFF);
        store::detail::Writer payload{std::span{record}.subspan(store::header_size)};
        if (!store::detail::transfer(payload, old, true, false, false, false, false, false, 6)) {
            return false;
        }
        store::detail::Writer header{std::span{record}.first(store::header_size)};
        header.word(store::detail::magic);
        header.field(std::uint16_t{6});
        header.field(static_cast<std::uint16_t>(payload.position));
        header.word(7);
        header.word(0);
        reseal(record);
        const auto result = store::decode(record, restored);
        if (enabled) {
            if (!result || !restored.model.multiswitch_beep ||
                !store::encode(restored, 7, record) || (record != upgraded)) {
                return false;
            }
        } else if (result || (result.status.code != store::Error::field)) {
            return false;
        }
    }
    return true;
}
static_assert(sound_options());

constexpr bool curve_storage() {
    auto state = fixture();
    for (std::size_t i{0}; i < state.model.curves.size(); ++i) {
        state.model.curves[i] = {{-75, -25, 60}, {80, -60, 30, -90, 50}};
    }
    for (std::size_t i{0}; i < state.model.inputs.size(); ++i) {
        state.model.inputs[i].curve = static_cast<std::uint8_t>(i % 5);
    }
    for (std::size_t i{0}; i < state.model.mixes.size(); ++i) {
        state.model.mixes[i].curve = static_cast<std::uint8_t>(i % 5);
    }
    store::Record record{}, again{};
    store::State restored{};
    if (!store::encode(state, 42, record) || !store::decode(record, restored) ||
        (restored.model.curves != state.model.curves) || !store::encode(restored, 42, again) ||
        (record != again)) {
        return false;
    }
    for (std::size_t i{0}; i < state.model.inputs.size(); ++i) {
        if (restored.model.inputs[i].curve != state.model.inputs[i].curve) {
            return false;
        }
    }
    for (std::size_t i{0}; i < state.model.mixes.size(); ++i) {
        if (restored.model.mixes[i].curve != state.model.mixes[i].curve) {
            return false;
        }
    }
    // Corrupt the first inner x ordering and both kinds of serialized selection.
    for (const auto offset : {store::header_size + 772 + 1, store::header_size + 772 + 32,
                              store::header_size + 772 + 32 + coretx::max_input_lines}) {
        auto damaged = record;
        damaged[offset] = 127;
        reseal(damaged);
        if (store::decode(damaged, restored).status.code != store::Error::model) {
            return false;
        }
    }
    const auto original = fixture();
    for (std::uint16_t version{store::oldest_format_version}; version < store::telemetry_format_version;
         ++version) {
        record.fill(0xFF);
        store::detail::Writer payload{std::span{record}.subspan(store::header_size)};
        const store::detail::StateView<const coretx::Model, const coretx::ControlSetup> old{
            original.model, original.setup};
        if (!store::detail::transfer(payload, old, version >= 7, version >= 8, version >= 9,
                                     version >= 10, version >= 11, version >= 12, version)) {
            return false;
        }
        store::detail::Writer header{std::span{record}.first(store::header_size)};
        header.word(store::detail::magic);
        header.field(version);
        header.field(static_cast<std::uint16_t>(payload.position));
        header.word(42);
        header.word(0);
        reseal(record);
        restored = state;
        if (!store::decode_parts(record, restored.model, restored.setup) ||
            (restored.model.curves != coretx::Model{}.curves)) {
            return false;
        }
        for (const auto& line : restored.model.inputs) {
            if (line.curve != 0) {
                return false;
            }
        }
        for (const auto& line : restored.model.mixes) {
            if (line.curve != 0) {
                return false;
            }
        }
        restored = state;
        if (!store::select_into(record, record, restored) ||
            (restored.model.curves != coretx::Model{}.curves)) {
            return false;
        }
    }
    return true;
}
static_assert(curve_storage());

constexpr bool tank_storage() {
    auto state = fixture();
    state.model.mixes.resize<17>();
    for (auto& line : state.model.mixes) {
        line = {};
        line.destination = 15;
    }
    coretx::TankMixer tank{true, 6, 7, 10, 11, 73, 20};
    tank.third_motor = true;
    tank.third_channel = 14;
    if (!coretx::configure_tank(state.model, tank) ||
        (state.model.mixes.size() != coretx::max_mix_lines)) {
        return false;
    }
    tank = state.model.tank;
    state.model.curves[tank.third_curve - 1].x[2] = 30;
    state.model.curves[tank.third_curve - 1].y.back() = 80;
    store::Record record{}, again{};
    store::State restored{};
    if (!store::encode(state, 42, record) || !store::decode(record, restored) ||
        (restored.model.tank != tank) || (restored.model.curves != state.model.curves) ||
        !store::encode(restored, 42, again) || (record != again)) {
        return false;
    }
    for (std::size_t i{0}; i < state.model.mixes.size(); ++i) {
        if (restored.model.mixes[i].role != state.model.mixes[i].role) {
            return false;
        }
    }
    auto no_reversal = tank;
    no_reversal.reverse_steering = false;
    store::Record no_reversal_record{};
    if (!coretx::configure_tank(state.model, no_reversal) ||
        !store::encode(state, 42, no_reversal_record) ||
        !store::decode(no_reversal_record, restored) || restored.model.tank.reverse_steering ||
        !store::decode(record, restored) || !restored.model.tank.reverse_steering ||
        !coretx::configure_tank(state.model, tank)) {
        return false;
    }
    const auto length = static_cast<std::size_t>(record[6] | (std::uint16_t{record[7]} << 8));
    constexpr auto telemetry_bytes = 1 + 3 * coretx::telemetry::dashboard_pin_capacity;
    const auto extension = store::header_size + length - 11 - telemetry_bytes - 2;
    // Reject reserved config bits, altered ownership and truncated extension.
    for (const unsigned mutation : {0U, 1U, 2U}) {
        auto damaged = record;
        if (mutation == 0) {
            damaged[extension + 4] |= 0x80;
        } else if (mutation == 1) {
            damaged[extension + 5] &= 0xFC;
        } else {
            damaged[store::header_size + length - 1] = 0xFF;
            store::detail::Writer header{std::span{damaged}.subspan(6, 2)};
            header.field(static_cast<std::uint16_t>(length - 1));
        }
        reseal(damaged);
        if (store::decode(damaged, restored) || !store::encode(restored, 42, again) ||
            (again != record)) {
            return false;
        }
    }
    // All supported old formats reset module state even during in-place decode.
    const auto original = fixture();
    for (std::uint16_t version{6}; version <= 8; ++version) {
        store::Record old_record{};
        old_record.fill(0xFF);
        const store::detail::StateView<const coretx::Model, const coretx::ControlSetup> old{
            original.model, original.setup};
        store::detail::Writer payload{std::span{old_record}.subspan(store::header_size)};
        if (!store::detail::transfer(payload, old, version >= 7, version >= 8, false, false, false,
                                     false, version)) {
            return false;
        }
        store::detail::Writer header{std::span{old_record}.first(store::header_size)};
        header.word(store::detail::magic);
        header.field(version);
        header.field(static_cast<std::uint16_t>(payload.position));
        header.word(42);
        header.word(0);
        reseal(old_record);
        restored = state;
        if (!store::decode_parts(old_record, restored.model, restored.setup) ||
            (restored.model.tank != coretx::TankMixer{})) {
            return false;
        }
        for (const auto& line : restored.model.mixes) {
            if (line.role != coretx::MixRole::manual) {
                return false;
            }
        }
    }
    // Full serialized snapshots prove configuration failures leave the complete model intact.
    auto conflict = tank;
    conflict.left_channel = 15;
    if ((coretx::configure_tank(state.model, conflict).code != coretx::ErrorCode::tank_conflict) ||
        !store::encode(state, 42, again) || (again != record)) {
        return false;
    }
    auto disabled = tank;
    disabled.enabled = false;
    if (!coretx::configure_tank(state.model, disabled)) {
        return false;
    }
    state.model.mixes.resize<19>();
    state.model.mixes[17].destination = 15;
    state.model.mixes[18].destination = 15;
    if (!store::encode(state, 42, record) ||
        (coretx::configure_tank(state.model, tank).code != coretx::ErrorCode::capacity) ||
        !store::encode(state, 42, again) || (again != record)) {
        return false;
    }
    // A final partially populated roles byte must have zero padding.
    state.model.mixes.clear();
    if (!state.model.mixes.try_push_back(coretx::MixLine{.destination = 15}) ||
        !state.model.mixes.try_push_back(coretx::MixLine{.destination = 15}) ||
        !coretx::configure_tank(state.model, tank) || !store::encode(state, 42, record)) {
        return false;
    }
    const auto short_length = static_cast<std::size_t>(record[6] | (std::uint16_t{record[7]} << 8));
    record[store::header_size + short_length - telemetry_bytes - 3] |= 0x80;
    reseal(record);
    return store::decode(record, restored).status.code == store::Error::field;
}
static_assert(!coretx::firmware::features::tankmix || tank_storage());

constexpr bool tank_unavailable_storage() {
    auto state = fixture();
    state.model.tank.steering_percent = 73;
    state.model.tank.reverse_steering = false;
    store::Record record{};
    store::State restored{};
    if (!store::encode(state, 42, record) || !store::decode(record, restored) ||
        (restored.model.tank != state.model.tank)) {
        return false;
    }
    auto requested = state.model.tank;
    requested.enabled = true;
    const auto status = coretx::configure_tank(state.model, requested);
    store::Record unchanged{};
    if (status.code != coretx::ErrorCode::tank_unavailable ||
        status.stage != coretx::Stage::model || status.index != 0 ||
        !store::encode(state, 42, unchanged) || unchanged != record) {
        return false;
    }
    const auto length = static_cast<std::size_t>(record[6] | (std::uint16_t{record[7]} << 8));
    constexpr auto telemetry_bytes = 1 + 3 * coretx::telemetry::DashboardSettings{}.pins.size();
    const auto extension =
        store::header_size + length - telemetry_bytes - 7 - (state.model.mixes.size() + 3) / 4;
    record[extension] |= 1;
    reseal(record);
    const auto unsupported = store::decode(record, restored);
    store::Record supported{};
    if (!store::encode(state, 43, supported)) {
        return false;
    }
    const auto selection = store::select_into(record, supported, restored);
    return (unsupported.status.code == store::Error::module_unavailable) &&
           (selection.status.code == store::Error::module_unavailable);
}
static_assert(coretx::firmware::features::tankmix || tank_unavailable_storage());

void torn_writes() {
    auto old = fixture();
    auto newer = old;
    newer.model.inputs[0].weight_percent = coretx::InputWeight::constant<75>();
    store::Record active{};
    store::Record previous{};
    store::Record next{};
    CHECK(store::encode(old, 7, active));
    CHECK(store::encode(old, 6, previous));
    CHECK(store::encode(newer, 8, next));
    for (const auto length :
         std::array<std::size_t, 13>{0, 1, 8, 12, 15, 16, 30, 92, 93, 626, 738, 1023, 1024}) {
        auto interrupted = previous;
        std::copy_n(next.begin(), length, interrupted.begin());
        const auto selection = store::select(active, interrupted);
        CHECK(selection);
        CHECK((selection.generation == 7) || (selection.generation == 8));
        store::State restored{};
        CHECK(store::decode(selection.slot == 0 ? active : interrupted, restored));
        store::State scratch{};
        const auto direct = store::select_into(active, interrupted, scratch);
        CHECK(direct && (direct.slot == selection.slot) &&
              (direct.generation == selection.generation));
        CHECK(scratch.model.multiswitch == restored.model.multiswitch);
        CHECK(scratch.model.inputs[0].weight_percent == restored.model.inputs[0].weight_percent);
        CHECK(restored.model.inputs[0].weight_percent.value() ==
              (selection.generation == 7 ? -100 : 75));
    }
    for (const auto length : std::array<std::size_t, 5>{1, 15, 16, 738, 1023}) {
        const auto selection = store::select(active, std::span{next}.first(length));
        CHECK(selection && (selection.slot == 0));
        CHECK(selection.slots[1].code == store::Error::truncated);
    }
    for (std::size_t i{0}; i < next.size(); ++i) {
        auto corrupt = next;
        corrupt[i] ^= 1;
        CHECK(!store::inspect(corrupt));
    }
}

void source_formats() {
    using coretx::SourceKind;
    for (std::uint16_t version{6}; version <= store::format_version; ++version) {
        const unsigned input_base = version >= 13 ? 32 : 16;
        const unsigned maximum_base = version >= 13 ? 48 : 32;
        for (unsigned code{0}; code < 128; ++code) {
            coretx::Source source{};
            store::detail::decode_source(static_cast<std::uint8_t>(code), source, version);
            const auto kind = code < input_base     ? SourceKind::analog
                              : code < maximum_base ? SourceKind::input
                              : code < 64           ? SourceKind::maximum
                                                    : SourceKind::switch_position;
            const unsigned base = code < input_base     ? 0
                                  : code < maximum_base ? input_base
                                  : code < 64           ? maximum_base
                                                        : 64;
            CHECK(source.kind == kind && source.index ==
                  (code == 127 ? coretx::dashboard_switch_index : code - base));
            CHECK(store::detail::source_code(source, version) == code);
        }
        const coretx::Source overflow{SourceKind::analog, static_cast<std::uint8_t>(input_base),
                                      false};
        CHECK(store::detail::source_code(overflow, version) == 128);
    }
    for (std::size_t index{0}; index < coretx::analog_count; ++index) {
        auto state = fixture();
        state.model.inputs[0].source = {SourceKind::analog, static_cast<std::uint8_t>(index), true};
        state.model.mixes[0].source = state.model.inputs[0].source;
        store::Record record{};
        store::State restored{};
        CHECK(store::encode(state, 1, record) && store::decode(record, restored));
        CHECK(restored.model.inputs[0].source.kind == SourceKind::analog &&
              restored.model.inputs[0].source.index == index &&
              restored.model.inputs[0].source.inverted);
        CHECK(restored.model.mixes[0].source.kind == SourceKind::analog &&
              restored.model.mixes[0].source.index == index &&
              restored.model.mixes[0].source.inverted);
    }
    for (std::uint16_t version{6}; version < store::format_version; ++version) {
        if (version > store::pre_elrs_arming_format) continue;
        auto state = fixture();
        auto& logical = state.model.logical_switches[0];
        logical.function = coretx::LogicalFunction::greater;
        logical.a = static_cast<std::uint8_t>(coretx::analog_count + 19);
        logical.b = static_cast<std::uint8_t>(coretx::analog_count);
        store::Record record{};
        record.fill(0xFF);
        const store::detail::StateView<const coretx::Model, const coretx::ControlSetup> old{
            state.model, state.setup};
        store::detail::Writer payload{std::span{record}.subspan(store::header_size)};
        CHECK(store::detail::transfer(payload, old, version >= 7, version >= 8, version >= 9,
                                      version >= 10, version >= 11, version >= 12, version));
        store::detail::Writer header{std::span{record}.first(store::header_size)};
        header.word(store::detail::magic);
        header.field(version);
        header.field(static_cast<std::uint16_t>(payload.position));
        header.word(1);
        header.word(0);
        reseal(record);
        store::State restored{};
        CHECK(store::decode(record, restored));
        CHECK(restored.model.logical_switches[0].a == logical.a &&
              restored.model.logical_switches[0].b == logical.b);
        if (version < 13) {
            // Historical kind/index fields cannot make new virtual analogs valid.
            state.model.inputs[0].source = {SourceKind::analog, 16, false};
            store::detail::Writer rejected{record};
            CHECK(!store::detail::transfer(rejected, old, version >= 7, version >= 8, version >= 9,
                                           version >= 10, version >= 11, version >= 12, version));
        }
    }
}

} // namespace

int main() {
    bind_history();
    CHECK(packed_field_boundaries());
    source_formats();
    if constexpr (coretx::firmware::features::tankmix) {
        CHECK(tank_storage());
    } else {
        CHECK(tank_unavailable_storage());
    }
    CHECK(curve_storage());
    CHECK(snapshot_extensions());
    CHECK(obsolete_formats_are_rejected());
    CHECK(roundtrip());
    CHECK(malformed_fields());
    CHECK(malformed_dense_fields());
    CHECK(generation_selection());
    CHECK(recovery_and_versions());
    torn_writes();
    std::puts("Binary storage tests passed");
}
