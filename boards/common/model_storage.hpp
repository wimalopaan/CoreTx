// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/model_codec.hpp"
#include "boards/common/model_converter.hpp"
#include "boards/common/model_migration.hpp"
#include "boards/common/radio_settings.hpp"
#include "boards/common/slot_transfer.hpp"
#include "coretx/ui/translation.hpp"
#include "boards/common/crsf_link.hpp"

#include <memory>
#include <optional>
#include <type_traits>

namespace coretx::firmware {

template <typename Memory, bool SingleModel = features::single_model_storage> class ModelStorage {
    static_assert(Memory::page_size == 64);
    static constexpr bool single_model = SingleModel;
    static_assert(!single_model || !features::storage_converter);
    struct ConversionAvailability {
        bool value{};
    };
    struct InPlace {
        const char* restore_message{};
        bool active{}, catalog_ready{}, restore_writable{}, write_present{}, replace_active{}, preview{};
    };

  public:
    constexpr void initialize(const afhds2a::TxId transmitter) noexcept {
        stage_ = Stage::wait;
        transfer_ = {};
        loaded_ = writable_ = dirty_ = changed_ = switch_after_ = false;
        trim_save_pending_ = false;
        directory_valid_ = false;
        resettable_ = directory_damaged_ = slot_damaged_ = false;
        resetting_ = false;
        if constexpr (features::storage_converter) {
            conversion_available_.value = false;
        }
        detected_version_.reset();
        expected_version_ = models::format_version;
        directory_empty_ = scan_empty_ = slot_empty_ = true;
        active_ = target_ = copy_target_ = 0;
        bank_ = directory_bank_ = 0;
        directory_generation_ = 0;
        greatest_hardware_revision_ = 0;
        if constexpr (single_model) {
            in_place_ = {};
        }
        if constexpr (features::usb_live_model && !single_model) {
            live_restore_ = {};
        }
        entries_.fill({});
        message_ = coretx::ui::tr::models_loading;
        make_diagnostic_model(data_.model);
        data_.radio = {};
        data_.baud_index = 1;
        models::default_name(data_.name, 0);
        transmitter_ = transmitter;
        data_.radio.transmitter = transmitter;
    }
    [[nodiscard]] constexpr models::Data& data() noexcept { return data_; }
    [[nodiscard]] constexpr const models::Data& data() const noexcept { return data_; }
    [[nodiscard]] constexpr const auto& entries() const noexcept { return entries_; }
    [[nodiscard]] constexpr std::size_t active() const noexcept { return active_; }
    [[nodiscard]] constexpr std::uint32_t next_hardware_revision() const noexcept {
        return greatest_hardware_revision_ + 1U;
    }
    [[nodiscard]] constexpr bool replacing_model() const noexcept {
        if constexpr (single_model) {
            return in_place_.active;
        }
        if constexpr (features::usb_live_model) {
            return stage_ == Stage::restore;
        }
        return false;
    }
    [[nodiscard]] constexpr bool loaded() const noexcept { return loaded_ && !replacing_model(); }
    [[nodiscard]] constexpr bool editable() const noexcept { return loaded() && writable_; }
    [[nodiscard]] constexpr bool catalog_loaded() const noexcept {
        if constexpr (single_model) {
            return in_place_.catalog_ready && !replacing_model();
        }
        return true;
    }
    constexpr bool load_catalog() noexcept {
        if constexpr (single_model) {
            if (!in_place_.catalog_ready && editable() && !busy()) {
                target_ = active_ == 0 ? 1 : 0;
                bank_ = 0;
                start_in_place();
                stage_ = Stage::background_scan;
                message_ = coretx::ui::tr::models_loading;
            }
            return catalog_loaded();
        }
        return true;
    }
    [[nodiscard]] constexpr bool can_initialize() const noexcept { return resettable_; }
    [[nodiscard]] constexpr bool recovery_required() const noexcept { return resettable_; }
    [[nodiscard]] constexpr bool can_convert() const noexcept {
        if constexpr (features::storage_converter) {
            return resettable_ && conversion_available_.value && !busy();
        }
        return false;
    }
    bool convert_models() noexcept {
        if constexpr (features::storage_converter) {
            if (!can_convert() || !conversion_.confirm()) {
                return false;
            }
            conversion_available_.value = resettable_ = loaded_ = writable_ = false;
            dirty_ = trim_save_pending_ = false;
            stage_ = Stage::converting;
            message_ = coretx::ui::tr::models_converting;
            return true;
        }
        return false;
    }
    [[nodiscard]] constexpr std::optional<std::uint8_t> detected_version() const noexcept {
        return detected_version_;
    }
    [[nodiscard]] constexpr std::uint8_t expected_version() const noexcept {
        return expected_version_;
    }
    constexpr bool initialize_models() noexcept {
        if (!resettable_ || busy()) {
            return false;
        }
        start_in_place();
        models::four_channel_model(data_.model);
        data_.hardware_revision = models::review_required;
        data_.radio = {transmitter_, {}, RadioOutput::off, afhds2a::ChannelMode::extended16};
        data_.baud_index = static_cast<std::uint8_t>(crsf_default_baudrate_index);
        models::default_name(data_.name, 0);
        resettable_ = false;
        if constexpr (features::storage_converter) {
            conversion_available_.value = false;
        }
        resetting_ = true;
        loaded_ = writable_ = changed_ = false;
        dirty_ = trim_save_pending_ = false;
        reset_index_ = 0;
        model_migration::Record marker{};
        model_migration::encode(model_migration::Kind::reset, models::format_version, marker);
        std::copy(marker.begin(), marker.end(), record_.begin());
        stage_ = Stage::reset_marker;
        message_ = coretx::ui::tr::models_saving;
        return true;
    }
    [[nodiscard]] constexpr bool busy() const noexcept {
        return (stage_ != Stage::ready) || dirty_;
    }
    [[nodiscard]] constexpr bool background_loading() const noexcept {
        return !single_model && loaded_ && (stage_ == Stage::background_scan);
    }
    [[nodiscard]] constexpr bool owns_memory() const noexcept {
        return (stage_ != Stage::wait) && (stage_ != Stage::ready);
    }
    [[nodiscard]] constexpr const char* message() const noexcept { return message_; }
    [[nodiscard]] constexpr bool take_changed() noexcept {
        const bool changed = changed_;
        changed_ = false;
        return changed;
    }
    constexpr bool save() noexcept {
        if (!editable()) {
            return false;
        }
        if constexpr (features::switch_labels) {
            if (data_.model.has_switch_label_settings() || has_output_names(data_.model)) {
                models::Record check;
                if (!models::encode(data_, active_, true, 0, check)) {
                    message_ = features::output_names ? coretx::ui::tr::model_names_no_space
                                                      : coretx::ui::tr::switch_labels_no_space;
                    return false;
                }
            }
        }
        dirty_ = true;
        trim_save_pending_ = false;
        return true;
    }
    inline static constexpr DurationUs trim_save_delay{500'000};
    constexpr bool save_trims(const TimestampUs now) noexcept {
        if (!editable()) {
            return false;
        }
        dirty_ = true;
        trim_save_pending_ = true;
        trim_changed_at_ = now;
        message_ = coretx::ui::tr::models_saving;
        return true;
    }
    [[nodiscard]] constexpr bool export_active(models::Record& record) const noexcept {
        return loaded_ && writable_ && !busy() &&
               models::encode(data_, active_, true, entries_[active_].generation, record);
    }
    [[nodiscard]] constexpr models::Record* transfer_buffer() noexcept {
        return available() ? &record_ : nullptr;
    }
    // The caller must enforce RF-off and explicit sender-side confirmation.
    constexpr bool import_active(const models::Record& record,
                                 const bool preserve_review = false) noexcept {
        if (!decode_import(record, preserve_review)) {
            return false;
        }
        if constexpr (single_model) {
            // The directory already selects this slot; commit only its new journal bank.
            in_place_.replace_active = true;
        }
        return begin_save(active_, true, !single_model);
    }

    constexpr bool preview_active(const models::Record& record, const bool bench = false) noexcept
        requires(single_model || features::usb_live_model)
    {
        if constexpr (single_model) {
            if (!decode_import(record, false, ImportRf::live_settings)) {
                return false;
            }
            in_place_.active = false;
            in_place_.preview = true;
        } else {
            if (!decode_import(record, bench, bench ? ImportRf::preserve : ImportRf::off)) {
                return false;
            }
            data_ = scratch_;
            live_restore_.preview = true;
            live_restore_.bench = bench;
        }
        changed_ = true;
        return true;
    }

    constexpr bool save_preview() noexcept
        requires(single_model || features::usb_live_model)
    {
        if constexpr (single_model) {
            if (!in_place_.preview || !available()) return false;
            start_in_place();
            in_place_.replace_active = true;
        } else {
            if (!live_restore_.preview || !available()) return false;
            scratch_ = data_;
            live_restore_.save_failed = false;
        }
        return begin_save(active_, true, false);
    }

    constexpr bool discard_preview() noexcept
        requires(single_model || features::usb_live_model)
    {
        if constexpr (single_model) {
            if (!in_place_.preview || !available()) return false;
            start_in_place();
            start_restore(coretx::ui::tr::models_loaded, true);
        } else {
            if (!live_restore_.preview || !available()) return false;
            start_live_restore(coretx::ui::tr::models_loaded);
        }
        return true;
    }

    [[nodiscard]] constexpr bool bench_save_failed() const noexcept
        requires(features::usb_live_model && !single_model)
    {
        return live_restore_.save_failed;
    }

    constexpr bool confirm_review(const std::uint32_t revision) noexcept {
        if (!available() || (revision == models::review_required)) {
            return false;
        }
        stage_model();
        working_model().hardware_revision = revision;
        return begin_save(active_, true, true);
    }
    constexpr bool select(const std::size_t index) noexcept {
        if (!available()) {
            return false;
        }
        if ((index >= models::count) || !entries_[index].present) {
            message_ = coretx::ui::tr::models_none;
            return false;
        }
        if (index == active_) {
            return true;
        }
        target_ = index;
        bank_ = entries_[index].bank;
        start_in_place();
        stage_ = Stage::select;
        message_ = coretx::ui::tr::models_loading_one;
        return true;
    }
    constexpr bool create(const bool copy, const std::size_t source = models::count) noexcept {
        if (!available()) {
            return false;
        }
        if (!catalog_loaded()) {
            message_ = coretx::ui::tr::models_loading;
            return false;
        }
        if (source > models::count) {
            message_ = coretx::ui::tr::models_none;
            return false;
        }
        std::size_t index =
            !copy && (source < models::count) && !entries_[source].present ? source : 0;
        while ((index < models::count) && entries_[index].present)
            ++index;
        if (index == models::count) {
            message_ = coretx::ui::tr::models_full;
            return false;
        }
        if (copy && (source < models::count) && (source != active_)) {
            if (!entries_[source].present) {
                message_ = coretx::ui::tr::models_none;
                return false;
            }
            copy_target_ = index;
            target_ = source;
            bank_ = entries_[source].bank;
            start_in_place();
            stage_ = Stage::copy;
            return true;
        }
        stage_model();
        auto& next = working_model();
        if (!copy) {
            models::four_channel_model(next.model);
            next.radio = {transmitter_, {}, RadioOutput::off, afhds2a::ChannelMode::extended16};
            next.baud_index = 1;
        }
        models::default_name(next.name, index);
        next.hardware_revision = models::review_required;
        return begin_save(index, true, true);
    }
    constexpr bool rename(const std::size_t index, const models::Name& name) noexcept {
        if (!available()) {
            return false;
        }
        if ((index >= models::count) || !entries_[index].present) {
            message_ = coretx::ui::tr::models_none;
            return false;
        }
        if (index == active_) {
            const auto old = data_.name;
            data_.name = name;
            if (!models::valid_data(data_, transmitter_)) {
                data_.name = old;
                message_ = coretx::ui::tr::models_invalid_name;
                return false;
            }
            return save();
        }
        pending_name_ = name;
        target_ = index;
        bank_ = entries_[index].bank;
        start_in_place();
        stage_ = Stage::rename;
        return true;
    }
    constexpr bool erase(const std::size_t index) noexcept {
        if (!available()) {
            return false;
        }
        if ((index >= models::count) || !entries_[index].present) {
            message_ = coretx::ui::tr::models_none;
            return false;
        }
        if (index == active_) {
            message_ = coretx::ui::tr::models_active_delete;
            return false;
        }
        stage_model();
        models::default_name(working_model().name, index);
        return begin_save(index, false, false);
    }
    constexpr void service(const TimestampUs now, const StorageProbeResult probe,
                           const Model& initial, const RadioSettings radio) noexcept {
        if constexpr (features::storage_converter) {
            if ((stage_ == Stage::conversion_check) || (stage_ == Stage::converting)) {
                conversion_.service(now);
                using State = ModelConversion<Memory>::State;
                if (conversion_.state() == State::preview) {
                    conversion_available_.value = resettable_ = true;
                    finish(coretx::ui::tr::models_version, false);
                } else if (conversion_.state() == State::failed) {
                    conversion_available_.value = false;
                    resettable_ = true;
                    finish(conversion_.error(), false);
                } else if (conversion_.state() == State::complete) {
                    initialize(transmitter_);
                }
                return;
            }
        }
        if (stage_ == Stage::wait) {
            const auto selection = select_memory<Memory>(probe);
            if (selection == ProbeSelection::wait) {
                return;
            }
            if (selection != ProbeSelection::selected) {
                finish(coretx::ui::tr::models_unique_eeprom, false);
                return;
            }
            if (!coretx::validate(initial)) {
                finish(coretx::ui::tr::models_legacy_invalid, false);
                return;
            }
            if (&initial != &data_.model) {
                data_.model = initial;
            }
            data_.radio = radio;
            record_.fill(0xFF);
            stage_ = Stage::migration_load;
        }
        if (stage_ == Stage::ready) {
            if (!dirty_ || !writable_) {
                return;
            }
            if (trim_save_pending_ && ((now - trim_changed_at_) < trim_save_delay)) {
                return;
            }
            trim_save_pending_ = false;
            dirty_ = false;
            if constexpr (!single_model) {
                scratch_ = data_;
            }
            if (!begin_save(active_, true, false)) {
                return;
            }
        }
        for (;;) {
            if (!transfer_.active() && !start()) {
                return;
            }
            switch (transfer_.service(now)) {
            case Transfer::Result::busy:
                return;
            case Transfer::Result::failed:
                finish(Memory::error() == I2cError::none ? coretx::ui::tr::bad_request
                                                         : error_message(Memory::error()),
                       false);
                return;
            case Transfer::Result::mismatch:
                finish(coretx::ui::tr::models_error, false);
                return;
            case Transfer::Result::done:
                break;
            }
            if (!complete()) {
                return;
            }
        }
    }

  private:
    enum class ImportRf : std::uint8_t { off, live_settings, preserve };

    enum class Stage : std::uint8_t {
        wait,
        migration_load,
        directory_load,
        scan,
        active_scan,
        background_scan,
        ready,
        select,
        copy,
        rename,
        reset_marker,
        reset,
        reset_complete,
        write,
        directory,
        // Keep converter-free sender state values unchanged.
        conversion_check,
        converting,
        restore
    };
    using Transfer = SlotTransfer<Memory>;
    [[nodiscard]] constexpr std::uint16_t record_address() const noexcept {
        return models::bank_address(target_, bank_);
    }
    [[nodiscard]] constexpr std::span<std::uint8_t> directory_page() noexcept {
        return std::span{record_}.first(Memory::page_size);
    }
    [[nodiscard]] constexpr std::uint16_t directory_address() const noexcept {
        return static_cast<std::uint16_t>(models::directory_base + bank_ * Memory::page_size);
    }
    // Starts the EEPROM transfer of the current stage; false when the stage has none.
    constexpr bool start() noexcept {
        switch (stage_) {
        case Stage::migration_load:
            transfer_.read(model_migration::address, directory_page());
            return true;
        case Stage::directory_load:
            transfer_.read(directory_address(), directory_page());
            return true;
        case Stage::scan:
        case Stage::active_scan:
        case Stage::background_scan:
        case Stage::select:
        case Stage::copy:
        case Stage::rename:
        case Stage::restore:
            transfer_.read(record_address(), record_);
            return true;
        case Stage::write:
            // The first page holds the header; writing it last commits the record.
            transfer_.write(record_address(), record_, Memory::page_size);
            return true;
        case Stage::directory:
            transfer_.write(directory_address(), directory_page(), Memory::page_size);
            return true;
        case Stage::reset_marker:
        case Stage::reset_complete:
            transfer_.write(model_migration::address, directory_page(), Memory::page_size, false);
            return true;
        case Stage::reset: {
            // Erase the entire model area, retaining the reset marker until the new model commits.
            const auto address =
                static_cast<std::uint16_t>(models::base + reset_index_ * Memory::page_size);
            record_.fill(0xFF);
            transfer_.write(address, directory_page(), Memory::page_size, false);
            return true;
        }
        case Stage::wait:
        case Stage::ready:
        case Stage::conversion_check:
        case Stage::converting:
            break;
        }
        return false;
    }
    // Handles a completed transfer; true when the next stage needs another transfer.
#if defined(CORETX_KL16_FLASH_OPTIMIZATIONS) && CORETX_KL16_FLASH_OPTIMIZATIONS
    [[gnu::noinline]]
#endif
    [[nodiscard]] constexpr bool complete() noexcept {
        switch (stage_) {
        case Stage::migration_load:
            if (!std::all_of(record_.begin(), record_.begin() + Memory::page_size,
                             [](const auto b) { return b == 0xFF; })) {
                if constexpr (features::storage_converter) {
                    model_migration::Record marker{};
                    std::copy_n(record_.begin(), marker.size(), marker.begin());
                    model_migration::Info info{};
                    const auto status = model_migration::decode(marker, info);
                    if ((status == model_migration::Status::invalid) ||
                        ((status == model_migration::Status::valid) &&
                         (info.kind == model_migration::Kind::conversion) &&
                         (info.target == converter_target))) {
                        stage_ = Stage::conversion_check;
                        message_ = coretx::ui::tr::models_loading;
                        conversion_.initialize(transmitter_);
                        return false;
                    }
                }
                resettable_ = true;
                finish(coretx::ui::tr::models_migration, false);
                return false;
            }
            stage_ = Stage::directory_load;
            return true;
        case Stage::reset_marker:
            stage_ = Stage::reset;
            return true;
        case Stage::reset_complete:
            resetting_ = false;
            changed_ = true;
            detected_version_.reset();
            expected_version_ = models::format_version;
            finish(coretx::ui::tr::models_saved, true);
            return false;
        case Stage::reset:
            ++reset_index_;
            if constexpr (models::wide_layout) {
                if ((models::base + reset_index_ * Memory::page_size) ==
                    models::legacy_directory_base) {
                    reset_index_ += models::bank_gap / Memory::page_size;
                }
            }
            if ((models::base + reset_index_ * Memory::page_size) == model_migration::address) {
                ++reset_index_;
            }
            if ((models::base + reset_index_ * Memory::page_size) < models::memory_size) {
                return true;
            }
            entries_.fill({});
            if constexpr (single_model) {
                in_place_.catalog_ready = true;
            }
            active_ = 0;
            directory_bank_ = 0;
            directory_generation_ = 0;
            directory_damaged_ = slot_damaged_ = false;
            stage_model();
            return begin_save(0, true, true);
        case Stage::directory_load:
            return load_directory();
        case Stage::scan:
        case Stage::active_scan:
        case Stage::background_scan:
            return scan_record();
        case Stage::select:
        case Stage::copy:
        case Stage::rename: {
            models::Info info{};
            auto& next = working_model();
            if ((models::decode(record_, target_, transmitter_, next, info) != 1) ||
                !info.present || (info.checksum != entries_[target_].checksum)) {
                finish(coretx::ui::tr::models_error, false);
                return false;
            }
            if (stage_ == Stage::copy) {
                next.hardware_revision = models::review_required;
                models::default_name(next.name, copy_target_);
                return begin_save(copy_target_, true, true);
            }
            if (stage_ == Stage::rename) {
                next.name = pending_name_;
                return begin_save(target_, true, false);
            }
            switch_after_ = true;
            start_directory();
            return true;
        }
        case Stage::write: {
            models::Info info{};
            if constexpr (single_model) {
                // SlotTransfer already compared the readback with the verified encode.
                coretx::storage::detail::Reader crc{std::span{record_}.last(4)};
                crc.word(info.checksum);
                info.generation = write_generation(target_);
                info.name = data_.name;
                info.present = in_place_.write_present;
                info.valid = true;
            } else {
                if (models::decode(record_, target_, transmitter_, scratch_, info) != 1) {
                    finish(coretx::ui::tr::models_error, false);
                    return false;
                }
            }
            observe_hardware_revision();
            info.bank = bank_;
            entries_[target_] = info;
            if constexpr (single_model) {
                if (in_place_.replace_active) {
                    in_place_.active = false;
                    in_place_.preview = false;
                    changed_ = true;
                }
            } else if constexpr (features::usb_live_model) {
                if (live_restore_.preview) {
                    changed_ = !live_restore_.bench;
                    live_restore_.preview = false;
                    live_restore_.bench = false;
                }
            }
            if (switch_after_) {
                start_directory();
                return true;
            }
            finish(coretx::ui::tr::models_saved, true);
            return false;
        }
        case Stage::restore:
            if constexpr (single_model) {
                models::Info info{};
                if ((models::decode(record_, active_, transmitter_, data_, info) != 1) ||
                    !info.present || (info.checksum != entries_[active_].checksum)) {
                    finish(coretx::ui::tr::models_error, false);
                    return false;
                }
                in_place_.active = false;
                changed_ = changed_ || !loaded_ || in_place_.preview;
                in_place_.preview = false;
                finish(in_place_.restore_message, in_place_.restore_writable);
            } else if constexpr (features::usb_live_model) {
                models::Info info{};
                const bool restored = models::decode(record_, active_, transmitter_, scratch_, info) == 1 &&
                                      info.present && info.checksum == entries_[active_].checksum;
                live_restore_.restored = restored;
                if (restored) data_ = scratch_;
                finish(restored ? live_restore_.restore_message : coretx::ui::tr::models_error,
                       restored && (!live_restore_.save_failed || live_restore_.bench));
            }
            return false;
        case Stage::directory:
            directory_bank_ = bank_;
            ++directory_generation_;
            if (switch_after_) {
                if constexpr (single_model) {
                    in_place_.active = false;
                } else {
                    data_ = scratch_;
                }
                active_ = target_;
                changed_ = !resetting_;
            }
            switch_after_ = false;
            if (resetting_) {
                record_.fill(0xFF);
                stage_ = Stage::reset_complete;
                return true;
            }
            finish(coretx::ui::tr::models_saved, true);
            return false;
        case Stage::wait:
        case Stage::ready:
        case Stage::conversion_check:
        case Stage::converting:
            break;
        }
        return false;
    }
    [[nodiscard]] constexpr bool scanning() const noexcept {
        return (stage_ == Stage::scan) || (stage_ == Stage::active_scan) ||
               (stage_ == Stage::background_scan);
    }
    constexpr bool available() noexcept {
        if (!editable()) {
            return false;
        }
        if (busy() || dirty_) {
            message_ = coretx::ui::tr::models_busy;
            return false;
        }
        return true;
    }
    constexpr bool decode_import(const models::Record& record,
                                 const bool preserve_review,
                                 const ImportRf rf = ImportRf::off) noexcept {
        if (!available() || (record[4] != models::format_version) ||
            (record[5] >= models::count)) {
            return false;
        }
        coretx::storage::detail::Reader header{record};
        header.position = 12;
        std::uint32_t source_transmitter{};
        header.word(source_transmitter);
        auto radio = data_.radio;
        const auto baud = data_.baud_index;
        const auto revision = preserve_review ? data_.hardware_revision : models::review_required;
        start_in_place();
        auto& next = working_model();
        models::Info info{};
        if ((models::decode(record, record[5], afhds2a::TxId{source_transmitter}, next, info) != 1) ||
            !info.present) {
            if constexpr (single_model) {
                finish(coretx::ui::tr::models_error, true);
            }
            return false;
        }
        if (rf == ImportRf::live_settings) {
            radio.output = next.radio.output;
            radio.channel_mode = next.radio.channel_mode;
        } else {
            if (rf == ImportRf::off) radio.output = RadioOutput::off;
            next.baud_index = baud;
        }
        if (rf != ImportRf::preserve) radio.receiver_output = next.radio.receiver_output;
        next.radio = radio;
        next.hardware_revision = revision;
        return true;
    }
    constexpr void finish(const char* message, const bool writable) noexcept {
        if constexpr (features::usb_live_model && !single_model) {
            if (live_restore_.preview && stage_ == Stage::write && !writable) {
                live_restore_.save_failed = true;
                if (!live_restore_.bench) {
                    start_live_restore(message);
                    return;
                }
                // Keep the model in use; a write error must not switch live channels.
                message_ = message;
                stage_ = Stage::ready;
                transfer_ = {};
                return;
            }
            if (stage_ == Stage::restore) {
                if (!writable && !live_restore_.restored) {
                    make_diagnostic_model(data_.model);
                    data_.hardware_revision = models::review_required;
                }
                live_restore_ = {};
                changed_ = true;
            }
        }
        if constexpr (single_model) {
            in_place_.replace_active = false;
            if (in_place_.active) {
                if ((stage_ != Stage::restore) && loaded_ && entries_[active_].present) {
                    start_restore(message, writable);
                    return;
                }
                in_place_.active = false;
                changed_ = changed_ || in_place_.preview;
                in_place_.preview = false;
                make_diagnostic_model(data_.model);
                data_.hardware_revision = models::review_required;
            }
        }
        message_ = message;
        writable_ = writable;
        stage_ = Stage::ready;
        transfer_ = {};
        loaded_ = true;
        if (!writable) {
            dirty_ = false;
            switch_after_ = false;
            if (resetting_) {
                resettable_ = true;
            }
        }
    }
    constexpr bool begin_save(const std::size_t target, const bool present,
                              const bool switch_after) noexcept {
        target_ = target;
        bank_ = entries_[target].valid ? static_cast<std::uint8_t>(1U - entries_[target].bank) : 0;
        if (!models::encode(working_model(), target, present, write_generation(target), record_)) {
            finish(coretx::ui::tr::models_error, false);
            return false;
        }
        if constexpr (single_model) {
            in_place_.write_present = present;
        }
        switch_after_ = switch_after;
        stage_ = Stage::write;
        message_ = coretx::ui::tr::models_saving;
        return true;
    }
    constexpr std::uint32_t write_generation(const std::size_t target) const noexcept {
        return entries_[target].valid ? entries_[target].generation + 1U : 0U;
    }
    constexpr models::Data& working_model() noexcept {
        if constexpr (single_model) {
            return data_;
        } else {
            return scratch_;
        }
    }
    constexpr void start_in_place() noexcept {
        if constexpr (single_model) {
            in_place_.active = true;
        }
    }
    constexpr void stage_model() noexcept {
        if constexpr (single_model) {
            start_in_place();
        } else {
            scratch_ = data_;
        }
    }
    constexpr void start_restore(const char* message, const bool writable) noexcept {
        in_place_.restore_message = message;
        in_place_.restore_writable = writable;
        target_ = active_;
        bank_ = entries_[active_].bank;
        transfer_ = {};
        stage_ = Stage::restore;
        message_ = coretx::ui::tr::models_loading_one;
    }
    constexpr void start_live_restore(const char* message) noexcept
        requires(features::usb_live_model && !single_model)
    {
        live_restore_.restore_message = message;
        target_ = active_;
        bank_ = entries_[active_].bank;
        transfer_ = {};
        stage_ = Stage::restore;
        message_ = coretx::ui::tr::models_loading_one;
    }
    constexpr void start_directory() noexcept {
        bank_ = static_cast<std::uint8_t>(1U - directory_bank_);
        record_.fill(0xFF);
        coretx::storage::detail::Writer out{std::span{record_}.first(Memory::page_size)};
        out.word(models::directory_magic);
        out.field(std::uint8_t{1});
        out.field(static_cast<std::uint8_t>(target_));
        out.word(directory_generation_ + 1U);
        coretx::storage::detail::Writer crc{std::span{record_}.subspan(Memory::page_size - 4, 4)};
        crc.word(coretx::storage::crc32(std::span{record_}.first(Memory::page_size - 4)));
        stage_ = Stage::directory;
    }
    constexpr bool load_directory() noexcept {
        const auto bytes = std::span{record_}.first(Memory::page_size);
        const bool empty =
            std::all_of(bytes.begin(), bytes.end(), [](auto b) { return b == 0xFF; }) ||
            ((bytes[0] == 0) && (((bytes[1] == 'I') && (bytes[2] == 'R') && (bytes[3] == '1')) ||
                                 ((bytes[1] == 0xFF) && (bytes[2] == 0xFF) && (bytes[3] == 0xFF))));
        coretx::storage::detail::Reader in{bytes};
        coretx::storage::detail::Reader crc{bytes.last(4)};
        std::uint32_t magic{}, generation{}, checksum{};
        std::uint8_t version{}, index{};
        in.word(magic);
        in.field(version);
        in.field(index);
        in.word(generation);
        crc.word(checksum);
        const bool recognized =
            !empty && (magic == models::directory_magic) &&
            (checksum == coretx::storage::crc32(bytes.first(Memory::page_size - 4)));
        if (recognized && (version != 1)) {
            resettable_ = true;
            detected_version_ = version;
            expected_version_ = 1;
            finish(coretx::ui::tr::models_directory_version, false);
            return false;
        }
        const bool valid =
            recognized && (index < models::count) &&
            std::all_of(bytes.begin() + 10, bytes.end() - 4, [](auto b) { return b == 0xFF; });
        if (valid) {
            if (directory_valid_) {
                const auto delta = generation - directory_generation_;
                if ((delta == 0x80000000U) || ((delta == 0) && (index != active_))) {
                    resettable_ = true;
                    finish(coretx::ui::tr::models_directory_ambiguous, false);
                    return false;
                }
                if ((delta != 0) && (delta < 0x80000000U)) {
                    active_ = index;
                    directory_generation_ = generation;
                    directory_bank_ = bank_;
                }
            } else {
                active_ = index;
                directory_generation_ = generation;
                directory_bank_ = bank_;
            }
            directory_valid_ = true;
        }
        directory_empty_ = directory_empty_ && empty;
        if (bank_ == 0) {
            bank_ = 1;
            return true;
        }
        if (!directory_valid_ && !directory_empty_) {
            directory_damaged_ = true;
        }
        bank_ = 0;
        target_ = directory_damaged_ ? 0 : active_;
        stage_ = directory_damaged_ ? Stage::scan : Stage::active_scan;
        start_in_place();
        return true;
    }
    constexpr bool scan_record() noexcept {
        models::Info info{};
        const auto status = models::decode(record_, target_, transmitter_, working_model(), info);
        if (status == 1) {
            observe_hardware_revision();
        }
        if (status == 3) {
            detected_version_ = record_[4];
            if constexpr (features::storage_converter) {
                if ((record_[4] >= coretx::storage::oldest_format_version) &&
                    (record_[4] < models::format_version)) {
                    stage_ = Stage::conversion_check;
                    message_ = coretx::ui::tr::models_loading;
                    conversion_.initialize(transmitter_);
                    return false;
                }
            }
            resettable_ = true;
            finish(coretx::ui::tr::models_version, false);
            return false;
        }
        if (status == 4) {
            resettable_ = true;
            finish(coretx::ui::tr::models_module_unavailable, false);
            return false;
        }
        scan_empty_ = scan_empty_ && (status == 0);
        slot_empty_ = slot_empty_ && (status == 0);
        auto& entry = entries_[target_];
        bool chosen = (status == 1) && !entry.valid;
        if ((status == 1) && entry.valid) {
            const auto delta = info.generation - entry.generation;
            if ((delta == 0x80000000U) || ((delta == 0) && (info.checksum != entry.checksum))) {
                resettable_ = true;
                finish(coretx::ui::tr::models_ambiguous, false);
                return false;
            }
            chosen = (delta != 0) && (delta < 0x80000000U);
        }
        if (chosen) {
            info.bank = bank_;
            entry = info;
            if constexpr (!single_model) {
                if ((target_ == active_) && info.present) {
                    data_ = scratch_;
                }
            }
        }
        if (bank_ == 0) {
            bank_ = 1;
            return true;
        }
        if (!entry.valid && !slot_empty_) {
            slot_damaged_ = true;
        }
        slot_empty_ = true;
        bank_ = 0;
        if (stage_ == Stage::active_scan) {
            if constexpr (single_model) {
                if (entry.valid && entry.present && directory_valid_) {
                    if (chosen) {
                        in_place_.active = false;
                        changed_ = true;
                        finish(coretx::ui::tr::models_loaded, true);
                        return false;
                    }
                    start_restore(coretx::ui::tr::models_loaded, true);
                    return true;
                }
            }
            stage_ = Stage::background_scan;
            target_ = active_ == 0 ? 1 : 0;
            if constexpr (!single_model && !features::full_model_scan_on_startup) {
                if (entry.valid && entry.present) {
                    loaded_ = changed_ = true;
                    return false;
                }
            }
            return true;
        }
        ++target_;
        if ((stage_ == Stage::background_scan) && (target_ == active_)) {
            ++target_;
        }
        if (target_ != models::count) {
            return true;
        }
        if (directory_damaged_ || slot_damaged_) {
            resettable_ = true;
            finish(directory_damaged_ ? coretx::ui::tr::models_directory_damaged
                                      : coretx::ui::tr::models_error,
                   false);
            return false;
        }
        if constexpr (single_model) {
            in_place_.catalog_ready = true;
        }
        if (scan_empty_ && directory_empty_) {
            writable_ = loaded_ = true;
            stage_model();
            models::default_name(working_model().name, 0);
            return begin_save(0, true, true);
        }
        if (!entries_[active_].valid || !entries_[active_].present) {
            resettable_ = true;
            finish(coretx::ui::tr::models_active_missing, false);
            return false;
        }
        if constexpr (single_model) {
            start_restore(coretx::ui::tr::models_loaded, true);
            return true;
        }
        if (!loaded_) {
            changed_ = true;
        }
        finish(coretx::ui::tr::models_loaded, true);
        return false;
    }
    models::Data data_{models::empty_model};
    [[no_unique_address]] std::conditional_t<single_model, DisabledFeature, models::Data> scratch_{
        [] {
            if constexpr (single_model) {
                return DisabledFeature{};
            } else {
                return models::Data{models::empty_model};
            }
        }()};
    [[no_unique_address]] std::conditional_t<single_model, InPlace, DisabledFeature> in_place_{};
    struct LiveRestore {
        const char* restore_message{};
        bool preview{}, save_failed{}, restored{}, bench{};
    };
    [[no_unique_address]] std::conditional_t<features::usb_live_model && !single_model,
                                             LiveRestore, DisabledFeature> live_restore_{};
    models::Name pending_name_{};
    models::Record record_{};
    [[no_unique_address]]
    std::conditional_t<features::storage_converter, ModelConversion<Memory>, DisabledFeature>
        conversion_{[](auto& storage) {
            if constexpr (features::storage_converter) {
                return ModelConversion<Memory>{storage.record_, storage.scratch_};
            } else {
                return DisabledFeature{};
            }
        }(*this)};
    std::array<models::Info, models::count> entries_{};
    Transfer transfer_{};
    afhds2a::TxId transmitter_{};
    const char* message_{coretx::ui::tr::models_loading};
    std::uint32_t directory_generation_{};
    constexpr void observe_hardware_revision() noexcept {
        const auto revision = working_model().hardware_revision;
        if (revision != models::review_required) {
            greatest_hardware_revision_ =
                std::max(greatest_hardware_revision_, revision);
        }
    }
    std::uint32_t greatest_hardware_revision_{};
    std::size_t active_{}, target_{}, copy_target_{};
    std::size_t reset_index_{};
    std::uint8_t bank_{}, directory_bank_{};
    Stage stage_{Stage::wait};
    TimestampUs trim_changed_at_{};
    bool trim_save_pending_{};
    bool loaded_{}, writable_{}, dirty_{}, changed_{}, switch_after_{};
    bool directory_valid_{}, directory_empty_{true}, scan_empty_{true};
    bool slot_empty_{true};
    bool resettable_{}, directory_damaged_{}, slot_damaged_{};
    bool resetting_{};
    [[no_unique_address]]
    std::conditional_t<features::storage_converter, ConversionAvailability, DisabledFeature>
        conversion_available_{};
    std::optional<std::uint8_t> detected_version_{};
    std::uint8_t expected_version_{models::format_version};
};

} // namespace coretx::firmware
