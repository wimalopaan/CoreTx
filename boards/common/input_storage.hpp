// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/crsf_link.hpp"
#include "boards/common/input_profile.hpp"
#include "boards/common/settings_storage.hpp"
#include "coretx/core/input_setup.hpp"
#include "coretx/storage/storage.hpp"
#include "coretx/ui/translation.hpp"

namespace coretx::firmware {
namespace input_storage {

inline constexpr std::uint16_t base_address = 14784;
inline constexpr std::size_t record_size = 128;
#if (defined(CORETX_X9E) && CORETX_X9E) || (defined(CORETX_MULTI_CRSF) && CORETX_MULTI_CRSF)
inline constexpr std::uint8_t format_version = features::x9e ? 13 : 12;
#else
inline constexpr std::uint8_t format_version = 9;
#endif
inline constexpr std::uint32_t magic = 0x31504E49; // Little-endian "INP1".
using Record = std::array<std::uint8_t, record_size>;
inline constexpr std::size_t legacy_auxiliaries = 11;
static_assert((base_address >= 14720) && ((base_address + (2 * record_size)) <= 16384));

struct Decoded {
    InputSetup setup{};
    std::uint32_t generation{};
    SettingsStatus status{SettingsStatus::invalid};
    [[nodiscard]] constexpr bool valid() const noexcept { return status == SettingsStatus::ready; }
};
[[nodiscard]] constexpr Record encode(const InputSetup& setup,
                                      const std::uint32_t generation) noexcept {
    Record bytes{};
    bytes.fill(0xFF);
    coretx::storage::detail::Writer writer{bytes};
    writer.word(magic);
    writer.field(format_version == 9 && setup.crsf_baud == unset_crsf_baud ? std::uint8_t{8}
                                                                          : format_version);
    writer.field(setup.extra_analog);
    const auto legacy_digital = features::x9e ? 0U : setup.digital_modes;
    writer.field(static_cast<std::uint8_t>(legacy_digital & 0xFFU));
    writer.field(
        static_cast<std::uint8_t>((setup.trim_beep ? 0U : 1U) | (setup.external_module ? 0U : 2U) |
                                  ((legacy_digital >> 8U) << 2U)));
    writer.word(generation);
    for (const auto mode : std::span{setup.modes}.first<legacy_auxiliaries>()) {
        writer.field(mode);
    }
    for (const auto axis : std::span{setup.calibration}.first<legacy_auxiliaries>()) {
        writer.field(axis.minimum);
        writer.field(axis.center);
        writer.field(axis.maximum);
    }
    writer.field(static_cast<std::uint8_t>(setup.bluetooth));
    writer.field(setup.bluetooth_baud);
    writer.field(setup.bluetooth_virtual);
    writer.field(static_cast<std::uint8_t>(setup.external_module_inverted));
    writer.word(setup.hardware_revision);
    writer.field(setup.backlight_timeout);
    writer.field(setup.crsf_baud);
#if (defined(CORETX_X9E) && CORETX_X9E) || (defined(CORETX_MULTI_CRSF) && CORETX_MULTI_CRSF)
    writer.field(static_cast<std::uint8_t>(setup.crsf2_enabled));
    writer.field(setup.crsf2_baud);
    writer.field(static_cast<std::uint8_t>(setup.crsf3_enabled));
    writer.field(setup.crsf3_baud);
#endif
    if constexpr (features::x9e) {
        writer.field(setup.modes.back());
        writer.field(setup.calibration.back().minimum);
        writer.field(setup.calibration.back().center);
        writer.field(setup.calibration.back().maximum);
        writer.word(setup.digital_modes);
    }
    coretx::storage::detail::Writer checksum{std::span{bytes}.last(4)};
    checksum.word(coretx::storage::crc32(std::span{bytes}.first(record_size - 4)));
    return bytes;
}
[[nodiscard]] constexpr std::uint32_t checksum(const Record& bytes) noexcept {
    std::uint32_t stored{};
    coretx::storage::detail::Reader reader{std::span{bytes}.last(4)};
    reader.word(stored);
    return stored;
}
[[nodiscard]] constexpr Decoded decode(const Record& bytes) noexcept {
    Decoded decoded{};
    if (std::all_of(bytes.begin(), bytes.end(), [](const auto value) { return value == 0xFF; })) {
        decoded.status = SettingsStatus::empty;
        return decoded;
    }
    if (checksum(bytes) != coretx::storage::crc32(std::span{bytes}.first(record_size - 4))) {
        return decoded;
    }
    coretx::storage::detail::Reader reader{bytes};
    std::uint32_t identifier{};
    std::uint8_t version{};
    std::uint8_t flags{};
    std::uint8_t digital{};
    reader.word(identifier);
    reader.field(version);
    reader.field(decoded.setup.extra_analog);
    reader.field(digital);
    reader.field(flags);
    reader.word(decoded.generation);
    if (identifier != magic) {
        return decoded;
    }
    if ((version < 1) || (version > format_version)) {
        decoded.status = SettingsStatus::version;
        return decoded;
    }
    for (auto& mode : std::span{decoded.setup.modes}.first<legacy_auxiliaries>()) {
        reader.field(mode);
    }
    for (auto& axis : std::span{decoded.setup.calibration}.first<legacy_auxiliaries>()) {
        reader.field(axis.minimum);
        reader.field(axis.center);
        reader.field(axis.maximum);
    }
    if (version >= 4) {
        std::uint8_t bluetooth{};
        reader.field(bluetooth);
        reader.field(decoded.setup.bluetooth_baud);
        if (bluetooth > 1) {
            return decoded;
        }
        decoded.setup.bluetooth = bluetooth != 0;
    }
    if (version >= 5) {
        reader.field(decoded.setup.bluetooth_virtual);
    }
    if (version >= 6) {
        std::uint8_t inverted{};
        reader.field(inverted);
        if (inverted > 1) {
            return decoded;
        }
        decoded.setup.external_module_inverted = inverted != 0;
    }
    if (version >= 7) {
        reader.word(decoded.setup.hardware_revision);
    }
    if (version >= 8) {
        reader.field(decoded.setup.backlight_timeout);
    }
    if (version >= 9) {
        reader.field(decoded.setup.crsf_baud);
    }
#if (defined(CORETX_X9E) && CORETX_X9E) || (defined(CORETX_MULTI_CRSF) && CORETX_MULTI_CRSF)
    if (version >= 11) {
        std::uint8_t enabled{};
        reader.field(enabled);
        reader.field(decoded.setup.crsf2_baud);
        if (enabled > 1) {
            return decoded;
        }
        decoded.setup.crsf2_enabled = enabled != 0;
    }
    if (version >= 12) {
        std::uint8_t enabled{};
        reader.field(enabled);
        reader.field(decoded.setup.crsf3_baud);
        if (enabled > 1) {
            return decoded;
        }
        decoded.setup.crsf3_enabled = enabled != 0;
    }
#endif
    if ((version < 5) &&
        std::any_of(decoded.setup.modes.begin(), decoded.setup.modes.end(),
                    [](const auto mode) { return mode > InputMode::six_position; })) {
        return decoded;
    }
    decoded.setup.trim_beep = (flags & 1U) == 0;
    if (version < 3) {
        if (digital > 1) {
            return decoded;
        }
        if (digital != 0) {
            for (std::size_t i{0}; i < input_profile.digital_slots; ++i) {
                decoded.setup.set_digital_mode(i, DigitalInputMode::two_position);
            }
            decoded.setup.external_module = input_profile.external_module_digital_mask == 0;
        }
    } else {
        decoded.setup.digital_modes = static_cast<std::uint16_t>(digital | ((flags >> 2U) << 8U));
        decoded.setup.external_module = (flags & 2U) == 0;
    }
    if constexpr (features::x9e) {
        if (version >= 13) {
            std::uint32_t modes{};
            reader.field(decoded.setup.modes.back());
            reader.field(decoded.setup.calibration.back().minimum);
            reader.field(decoded.setup.calibration.back().center);
            reader.field(decoded.setup.calibration.back().maximum);
            reader.word(modes);
            decoded.setup.digital_modes = static_cast<InputSetup::DigitalModes>(modes);
        } else {
            const auto defaults = x9e_input_defaults();
            decoded.setup.modes[10] = defaults.modes[10];
            decoded.setup.calibration[10] = defaults.calibration[10];
            decoded.setup.digital_modes = defaults.digital_modes;
        }
    }
    if (!reader.good ||
        (flags > (version == 1   ? 0U
                  : version == 2 ? 1U
                                 : 15U)) ||
        !valid_input_setup(decoded.setup) ||
        (decoded.setup.crsf_baud != unset_crsf_baud &&
         decoded.setup.crsf_baud >= crsf_baudrates.size()) ||
        !std::all_of(bytes.begin() + static_cast<std::ptrdiff_t>(reader.position), bytes.end() - 4,
                     [](const auto value) { return value == 0xFF; })) {
        return decoded;
    }
    if constexpr (features::x9e) {
        if (version < 10) {
            decoded.setup.modes[8] = decoded.setup.modes[9] = InputMode::pot;
        }
    }
    decoded.status = SettingsStatus::ready;
    return decoded;
}
struct Codec {
    using Value = InputSetup;
    using Record = input_storage::Record;
    using Decoded = input_storage::Decoded;
    static constexpr std::uint16_t base_address = input_storage::base_address;
    static constexpr bool overwrite_invalid = false;
    static constexpr Record encode(const InputSetup& setup,
                                   const std::uint32_t generation) noexcept {
        return input_storage::encode(setup, generation);
    }
    static constexpr Decoded decode(const Record& bytes) noexcept {
        return input_storage::decode(bytes);
    }
    static constexpr const InputSetup& value(const Decoded& decoded) noexcept {
        return decoded.setup;
    }
    static constexpr bool valid(const InputSetup& setup) noexcept {
        return valid_input_setup(setup) &&
               (setup.crsf_baud == unset_crsf_baud || setup.crsf_baud < crsf_baudrates.size());
    }
};
} // namespace input_storage

template <typename Memory>
class InputStorage : public SettingsStorage<Memory, input_storage::Codec> {
    using Base = SettingsStorage<Memory, input_storage::Codec>;

  public:
    constexpr explicit InputStorage(const bool sb_three_position = false) noexcept
        : Base(InputSetup{sb_three_position}) {}
    constexpr explicit InputStorage(const InputSetup& defaults) noexcept : Base(defaults) {}
    [[nodiscard]] constexpr const InputSetup& setup() const noexcept { return Base::value(); }
    [[nodiscard]] constexpr bool recover(const std::uint32_t revision) noexcept {
        auto setup = Base::value();
        setup.hardware_revision = revision;
        return revision != 0 && Base::recover(setup);
    }
    [[nodiscard]] constexpr bool save(InputSetup setup) noexcept {
        if (!Base::writable()) {
            return false;
        }
        setup.hardware_revision = Base::value().hardware_revision;
        if (!same_input_hardware(setup, Base::value())) {
            if (setup.hardware_revision == (unchecked_hardware_revision - 1U)) {
                Base::reject();
                return false;
            }
            ++setup.hardware_revision;
        }
        return Base::save(setup);
    }
    [[nodiscard]] constexpr const char* message() const noexcept {
        namespace tr = coretx::ui::tr;
        switch (Base::status()) {
        case SettingsStatus::ready:
        case SettingsStatus::empty:
        case SettingsStatus::saved:
            return nullptr;
        case SettingsStatus::loading:
            return tr::inputs_loading;
        case SettingsStatus::saving:
            return tr::saving;
        case SettingsStatus::missing:
            return tr::storage_no_eeprom;
        case SettingsStatus::multiple:
            return tr::storage_multiple;
        case SettingsStatus::version:
            return tr::storage_bad_version;
        case SettingsStatus::verify:
            return tr::storage_verify_error;
        case SettingsStatus::io_error:
            return tr::inputs_io_error;
        case SettingsStatus::invalid:
            return tr::inputs_invalid;
        }
        return tr::inputs_invalid;
    }
};

} // namespace coretx::firmware
