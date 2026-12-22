// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/radio/crsf.hpp"

#include <optional>
#include <string_view>
#ifndef CORETX_LEGACY_RADIO
#include <type_traits>
#endif

namespace coretx::crsf::config {

using Frame = std::array<std::uint8_t, CRSF_MAX_PACKET_LEN>;
inline constexpr std::size_t visible_rows = 4;
inline constexpr std::size_t maximum_value_bytes = 56;
enum class Error : std::uint8_t {
    none,
    timeout,
    malformed,
    capacity,
    unsupported,
    verification,
    link
};
enum class Mode : std::uint8_t { closed, devices, parameters };
enum class Command : std::uint8_t { idle, starting, running, confirmation, cancelling };

struct Parameter {
    std::string_view name{};
    std::string_view text{};
    std::string_view unit{};
    std::span<const std::uint8_t> children{};
    std::int64_t value{};
    std::int64_t minimum{};
    std::int64_t maximum{};
    std::int64_t step{};
    std::uint8_t parent{};
    std::uint8_t type{};
    std::uint8_t decimals{};
    std::uint8_t timeout{};
    std::uint8_t string_limit{};
    bool hidden{};

    [[nodiscard]] constexpr bool numeric() const noexcept {
        return (type <= CRSF_INT32) || (type == CRSF_FLOAT);
    }
    [[nodiscard]] constexpr bool editable() const noexcept {
        return numeric() || (type == CRSF_TEXT_SELECTION) ||
               ((type == CRSF_STRING) && (text.size() < maximum_value_bytes));
    }
};

namespace detail {
class Reader {
  public:
    constexpr explicit Reader(const std::span<const std::uint8_t> bytes) noexcept : bytes_(bytes) {}
    [[nodiscard]] constexpr std::uint8_t byte() noexcept {
        if (position_ == bytes_.size()) {
            valid_ = false;
            return 0;
        }
        return bytes_[position_++];
    }
    [[nodiscard]] constexpr std::uint32_t integer(const unsigned width) noexcept {
        std::uint32_t value{};
        for (unsigned i{0}; i < width; ++i) {
            value = (value << 8) | byte();
        }
        return value;
    }
    [[nodiscard]] constexpr std::string_view text() noexcept {
        const auto start = position_;
        while ((position_ < bytes_.size()) && (bytes_[position_] != 0))
            ++position_;
        if (position_ == bytes_.size()) {
            valid_ = false;
            return {};
        }
        const auto size = position_++ - start;
        // byte and character views have the same representation.
        return {reinterpret_cast<const char*>(bytes_.data() + start), size};
    }
    [[nodiscard]] constexpr bool valid() const noexcept { return valid_; }
    [[nodiscard]] constexpr bool remaining() const noexcept { return position_ < bytes_.size(); }
    [[nodiscard]] constexpr std::size_t position() const noexcept { return position_; }

  private:
    std::span<const std::uint8_t> bytes_;
    std::size_t position_{};
    bool valid_{true};
};

[[nodiscard]] constexpr std::int64_t signed_integer(const std::uint32_t value,
                                                    const unsigned width) noexcept {
    if (width == 1) {
        return std::bit_cast<std::int8_t>(static_cast<std::uint8_t>(value));
    }
    if (width == 2) {
        return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(value));
    }
    return std::bit_cast<std::int32_t>(value);
}
} // namespace detail

[[nodiscard]] inline std::optional<Parameter> parse(const std::span<const std::uint8_t> bytes,
                                                    const bool legacy_folder = false) noexcept {
    detail::Reader reader{bytes};
    Parameter result{};
    result.parent = reader.byte();
    const auto type = reader.byte();
    result.type = type & CRSF_FIELD_TYPE_MASK;
    result.hidden = (type & CRSF_FIELD_HIDDEN) != 0;
    result.name = reader.text();
    result.step = 1;
    if (result.type <= CRSF_INT32) {
        const unsigned width = 1U << (result.type / 2U);
        const bool signed_value = (result.type & 1U) != 0;
        const auto number = [&]() noexcept -> std::int64_t {
            const auto value = reader.integer(width);
            return signed_value ? detail::signed_integer(value, width) : std::int64_t{value};
        };
        result.value = number();
        result.minimum = number();
        result.maximum = number();
        (void)number();
        if (reader.remaining()) {
            result.unit = reader.text();
        }
    } else {
        switch (result.type) {
        case CRSF_FLOAT:
            result.value = detail::signed_integer(reader.integer(4), 4);
            result.minimum = detail::signed_integer(reader.integer(4), 4);
            result.maximum = detail::signed_integer(reader.integer(4), 4);
            (void)reader.integer(4);
            result.decimals = reader.byte();
            result.step = detail::signed_integer(reader.integer(4), 4);
            if (reader.remaining()) {
                result.unit = reader.text();
            }
            if ((result.decimals > 9) || (result.step <= 0)) {
                return {};
            }
            break;
        case CRSF_TEXT_SELECTION: {
            result.text = reader.text();
            result.value = reader.byte();
            result.minimum = reader.byte();
            result.maximum = reader.byte();
            (void)reader.byte();
            std::size_t options = 1;
            for (const auto character : result.text) {
                options += character == ';' ? 1U : 0U;
            }
            if (result.maximum >= static_cast<std::int64_t>(options)) {
                return {};
            }
            if (reader.remaining()) {
                result.unit = reader.text();
            }
            break;
        }
        case CRSF_STRING:
            result.text = reader.text();
            result.string_limit = reader.byte();
            if (result.text.size() > result.string_limit) {
                return {};
            }
            break;
        case CRSF_INFO:
            result.text = reader.text();
            break;
        case CRSF_COMMAND:
            result.value = reader.byte();
            result.timeout = reader.byte();
            if (reader.remaining()) {
                result.text = reader.text();
            }
            if (result.value > 6) {
                return {};
            }
            break;
        case CRSF_FOLDER: {
            if (legacy_folder && !reader.remaining()) {
                break;
            }
            const auto start = reader.position();
            while (reader.remaining() && (reader.byte() != 0xFF)) {
            }
            if ((reader.position() == start) || (bytes[reader.position() - 1] != 0xFF)) {
                return {};
            }
            result.children = bytes.subspan(start, reader.position() - start - 1);
            break;
        }
        default:
            break;
        }
    }
    if (!reader.valid() || ((result.numeric() || (result.type == CRSF_TEXT_SELECTION)) &&
                            ((result.minimum > result.maximum) || (result.value < result.minimum) ||
                             (result.value > result.maximum)))) {
        return {};
    }
    return result;
}

struct Device {
    std::array<char, 24> name{};
#ifndef CORETX_LEGACY_RADIO
    std::array<std::uint8_t, 12> identity{};
#endif
    TimestampUs seen{};
    std::uint8_t address{};
    std::uint8_t parameters{};
    std::uint8_t name_length{};
#ifndef CORETX_LEGACY_RADIO
    [[nodiscard]] bool same_identity(const Device& other) const noexcept {
        return address == other.address && parameters == other.parameters &&
               identity == other.identity &&
               std::string_view{name.data(), name_length} ==
                   std::string_view{other.name.data(), other.name_length};
    }
#endif
};

// Capacity and remote-link timing of a client; the firmware derives them from its CMake options.
struct Limits {
    // IDs 0..parameter_ids-1 fit the tree tables; each ID costs five bytes of RAM.
    std::size_t parameter_ids{256};
    std::size_t cache_bytes{1280};
    // Read timeout and repetitions for devices behind the RF link; the TX module keeps 500 ms / 2.
    std::uint32_t remote_timeout_ms{1000};
    std::uint8_t remote_retries{9};
#ifndef CORETX_LEGACY_RADIO
    std::size_t cache_slots{16};
    std::size_t cache_devices{1};
#endif
    std::size_t discovered_devices{4};
};

template <Limits L, std::array<std::uint8_t, L.cache_bytes>* ExternalPool = nullptr>
class BasicClient {
    inline static constexpr bool expanded_discovery =
        L.discovered_devices > Limits{}.discovered_devices;

  public:
    inline static constexpr std::size_t maximum_devices = L.discovered_devices;
#ifdef CORETX_LEGACY_RADIO
    inline static constexpr std::size_t cache_slots = 16;
    inline static constexpr bool routed_cache = false;
#else
    inline static constexpr std::size_t cache_slots = L.cache_slots;
    inline static constexpr bool routed_cache = L.cache_devices > 1;
#endif
    inline static constexpr std::size_t parameter_ids = L.parameter_ids;
    inline static constexpr std::size_t cache_bytes = L.cache_bytes;
    inline static constexpr std::size_t maximum_parameter_bytes = 256;
    inline static constexpr std::size_t maximum_chunks_bytes = 512;
    static_assert((parameter_ids > 0) && (parameter_ids <= 256), "CRSF IDs are one byte");
    static_assert(maximum_devices > 0 && maximum_devices < 255, "CRSF addresses are one byte");
    static_assert(cache_bytes >= maximum_parameter_bytes, "the cache must hold one parameter");
#ifndef CORETX_LEGACY_RADIO
    static_assert(cache_bytes <= 65'536, "cache offsets are two bytes");
    static_assert(cache_slots > 0 && cache_slots <= 256, "the cache cursor is one byte");
    static_assert(L.cache_devices > 0 && L.cache_devices < 255, "the cache owner is one byte");
#endif

    void open(const TimestampUs now) noexcept {
        close();
        mode_ = Mode::devices;
        set_error(Error::none);
        device_count_ = 0;
        if constexpr (expanded_discovery) {
            discovery_full_ = false;
        }
        ping_at_ = now;
        ping_sent_ = false;
    }
    void close() noexcept {
#ifndef CORETX_LEGACY_RADIO
        save_routed();
        stop();
        forget_device_trees();
    }
    void return_to_devices() noexcept {
        if (mode_ != Mode::parameters || pending_write() || command_ != Command::idle) {
            return;
        }
        stop();
        mode_ = Mode::devices;
        ping_sent_ = false;
    }
    void suspend() noexcept {
        const auto previous = mode_;
        stop();
        suspended_mode_ = previous;
    }

  private:
    void stop() noexcept {
#endif
        mode_ = Mode::closed;
        suspended_mode_ = Mode::closed;
        set_error(Error::none);
        waiting_ = false;
        write_pending_ = false;
        writing_ = false;
        command_ = Command::idle;
        pinned_ = 0;
        retry_ = 0;
        chunk_ = 0;
        assembly_size_ = 0;
    }
#ifdef CORETX_LEGACY_RADIO
    void suspend() noexcept {
        const auto previous = mode_;
        close();
        suspended_mode_ = previous;
    }
#else

  public:
#endif
    void resume(const TimestampUs now) noexcept {
        const auto previous = suspended_mode_;
        suspended_mode_ = Mode::closed;
        if (previous == Mode::closed) {
            open(now);
            return;
        }
        mode_ = previous;
        if (mode_ == Mode::devices) {
            ping_at_ = now;
            ping_sent_ = false;
#ifdef CORETX_LEGACY_RADIO
        } else {
#else
        } else if constexpr (!direct_cache) {
#endif
            refresh_folder();
        }
    }
    [[nodiscard]] Mode view_mode() const noexcept {
        return mode_ == Mode::closed ? suspended_mode_ : mode_;
    }
    void transport_lost() noexcept {
#ifndef CORETX_LEGACY_RADIO
        if constexpr (routed_cache) {
            if (routed_owner_ != no_owner) {
                routed_trees_[routed_owner_ - 1U].stale = true;
            }
        }
        forget_device_trees();
#endif
        if (mode_ != Mode::closed) {
            set_error(Error::link);
        }
        waiting_ = false;
        write_pending_ = false;
        writing_ = false;
        command_ = Command::idle;
    }
    void reset_stream() noexcept {
        if (waiting_ && !writing_) {
            chunk_ = 0;
            assembly_size_ = 0;
            waiting_ = false;
        }
    }
    [[nodiscard]] Mode mode() const noexcept { return mode_; }
    [[nodiscard]] Error error() const noexcept { return error_; }
    [[nodiscard]] std::optional<std::uint8_t> error_parameter() const noexcept {
        return error_parameter_;
    }
    [[nodiscard]] Command command() const noexcept { return command_; }
    [[nodiscard]] bool pending_write() const noexcept { return writing_ || write_pending_; }
    [[nodiscard]] std::size_t device_count() const noexcept { return device_count_; }
    [[nodiscard]] bool discovery_full() const noexcept {
        return expanded_discovery && discovery_full_;
    }
    [[nodiscard]] const Device& device(const std::size_t index) const noexcept {
        return devices_[index];
    }
    [[nodiscard]] const Device* selected_device() const noexcept {
        if (mode_ != Mode::parameters) {
            return nullptr;
        }
        for (std::size_t i{0}; i < device_count_; ++i) {
            if (devices_[i].address == destination_) {
                return &devices_[i];
            }
        }
        return nullptr;
    }
    [[nodiscard]] std::uint8_t folder() const noexcept { return focus_; }
    [[nodiscard]] std::uint8_t parent() const noexcept { return parent_[focus_]; }
    void pin(const std::uint8_t id) noexcept { pinned_ = id; }
    [[nodiscard]] std::optional<Parameter> parameter(const std::uint8_t id) const noexcept {
#ifdef CORETX_LEGACY_RADIO
        for (const auto& slot : slots_) {
            if ((slot.length != 0) && (slot.id == id)) {
                return parse(std::span{pool()}.subspan(slot.offset, slot.length));
            }
#else
        if (const auto* slot = cached_slot(id)) {
            return parse(std::span{pool()}.subspan(slot->offset, slot->length));
#endif
        }
        return {};
    }
    [[nodiscard]] bool failed(const std::uint8_t id) const noexcept {
        return flags_[id] == failed_flag;
    }
    [[nodiscard]] std::size_t count() const noexcept {
        std::size_t count{};
        for (unsigned id{first_[focus_]}, visited{0}; (id != 0) && (visited < 255);
             id = next_[id], ++visited) {
            count += (flags_[id] & hidden_flag) == 0 ? 1U : 0U;
        }
        return count;
    }
    [[nodiscard]] std::uint8_t item(std::size_t index) const noexcept {
        for (unsigned id{first_[focus_]}, visited{0}; (id != 0) && (visited < 255);
             id = next_[id], ++visited) {
            if ((flags_[id] & hidden_flag) != 0) {
                continue;
            }
            if (index-- == 0) {
                return static_cast<std::uint8_t>(id);
            }
        }
        return 0;
    }
    [[nodiscard]] std::optional<std::uint8_t> index(const std::uint8_t wanted) const noexcept {
        std::uint8_t index{};
        for (unsigned id{first_[focus_]}, visited{0}; (id != 0) && (visited < 255);
             id = next_[id], ++visited) {
            if ((flags_[id] & hidden_flag) == 0) {
                if (id == wanted) {
                    return index;
                }
                ++index;
            }
        }
        return {};
    }
    void window(const std::size_t first) noexcept {
        window_first_ = static_cast<std::uint8_t>(first);
        for (std::size_t i{0}; i < window_.size(); ++i) {
            const auto id = item(first + i);
#ifndef CORETX_LEGACY_RADIO
            if constexpr (routed_cache) {
                if (!prefetch_ && id != window_[i]) {
                    if (const auto* slot = cached_slot(id)) {
                        slot_use_[static_cast<std::size_t>(slot - slots_.data())] = ++cache_clock_;
                    }
                }
            }
#endif
            window_[i] = id;
        }
    }
    [[nodiscard]] bool busy() const noexcept {
        return (mode_ != Mode::closed) && (error_ != Error::link) &&
               ((mode_ == Mode::devices) || waiting_ || write_pending_ || writing_ ||
                (command_ != Command::idle) || (needed() != 0xFFFF));
    }
    void select(const std::size_t index) noexcept {
        if (error_ == Error::link) {
            return;
        }
        if (index >= device_count_) {
            set_error(Error::malformed);
            return;
        }
#ifdef CORETX_LEGACY_RADIO
        destination_ = devices_[index].address;
        total_ = devices_[index].parameters;
#else
        const auto& device = devices_[index];
        const bool same_tree = active_tree_ && destination_ == device.address;
        if (!same_tree && active_tree_) {
            save_device_tree();
        }
        destination_ = device.address;
        total_ = device.parameters;
#endif
        mode_ = Mode::parameters;
        focus_ = 0;
#ifdef CORETX_LEGACY_RADIO
        legacy_ = false;
        reset_tree();
#else
        if (same_tree) {
            folder_only_ = false;
            set_error(Error::none);
            window(0);
        } else {
            legacy_ = false;
            reset_tree();
            restore_device_tree();
        }
        active_tree_ = true;
#endif
    }
    // The caller must supply a freshly discovered device from the same physical link.
    [[nodiscard]] bool select_cached(const Device& observed) noexcept {
#ifndef CORETX_LEGACY_RADIO
        if (active_tree_ && destination_ == observed.address && error_ != Error::link) {
            for (std::size_t i{}; i < device_count_; ++i) {
                const auto& device = devices_[i];
                if (device.same_identity(observed)) {
                    select(i);
                    return true;
                }
            }
        }
#else
        (void)observed;
#endif
        return false;
    }
#ifndef CORETX_LEGACY_RADIO
    [[nodiscard]] bool routed_complete(const Device& observed, const std::size_t link) const noexcept {
        const auto owner = routed_index(observed, link);
        return owner != no_owner && routed_trees_[owner - 1U].complete &&
               !routed_trees_[owner - 1U].stale;
    }
    // A caller may use a freshly discovered device directly, or require a resident tree.
    [[nodiscard]] bool select_routed(const Device observed, const std::size_t link,
                                     const bool cached_only = false,
                                     const bool background = false) noexcept {
        if constexpr (!routed_cache) {
            (void)observed;
            (void)link;
            (void)cached_only;
            (void)background;
            return false;
        } else {
            auto owner = routed_index(observed, link);
            if (owner == no_owner && cached_only) {
                return false;
            }
            // A background scan must not cycle endlessly through a full set of device banks.
            if (owner == no_owner && background &&
                std::ranges::all_of(routed_trees_, [&](const auto& tree) {
                    return tree.valid &&
                           (tree.link != link || tree.device.address != observed.address);
                })) {
                return false;
            }
            if (owner != no_owner && owner == routed_owner_ &&
                mode_ == Mode::parameters && error_ != Error::link) {
                if (routed_trees_[owner - 1U].stale) {
                    validate_routed();
                }
                return true;
            }
            save_routed();
            stop();
            const bool cached = owner != no_owner;
            if (!cached) {
                owner = reserve_routed(observed, link);
            }
            activate_routed_owner(owner);
            auto& tree = routed_trees_[owner - 1U];
            tree.use = ++cache_clock_;
            devices_[0] = observed;
            device_count_ = 1;
            destination_ = observed.address;
            total_ = observed.parameters;
            focus_ = 0;
            mode_ = Mode::parameters;
            if (cached) {
                restore_metadata(tree);
                folder_only_ = false;
                if (tree.stale) {
                    validate_routed();
                }
                window(0);
            } else {
                legacy_ = false;
                reset_tree();
            }
            return true;
        }
    }
    void mark_routed_stale(const std::size_t link,
                           const std::optional<std::uint8_t> address = {}) noexcept {
        if constexpr (routed_cache) {
            for (auto& tree : routed_trees_) {
                if (tree.valid && tree.link == link && (!address || tree.device.address == *address)) {
                    tree.stale = true;
                }
            }
        }
    }
    void prefetch(const bool enabled) noexcept {
        if constexpr (routed_cache) {
            if (prefetch_ && !enabled) {
                window_.fill(0);
            }
            prefetch_ = enabled;
            if (!enabled) {
                window(window_first_);
            }
        }
    }
#endif
    void enter(const std::uint8_t id) noexcept {
        if ((mode_ != Mode::parameters) || (writing_ || write_pending_) ||
            (command_ != Command::idle) || (error_ == Error::link) || (id >= parameter_ids)) {
            return;
        }
        focus_ = id;
        window(0);
        if (waiting_ && (loading_ != id) && (parent_[loading_] != id)) {
            waiting_ = false;
            chunk_ = 0;
            assembly_size_ = 0;
        }
    }
    void refresh() noexcept {
        if (writing_ || write_pending_ || (command_ != Command::idle) || (error_ == Error::link)) {
            return;
        }
        const auto parent = parent_[focus_];
        // Definitions can change hidden fields, option lists and folder membership.
        // Rebuild the tree, with the displayed folder serviced before the root/BFS.
        reset_tree();
        parent_[focus_] = parent;
    }
    void refresh_folder() noexcept {
        invalidate_folder(focus_);
    }

  private:
    void invalidate_folder(const std::uint8_t folder) noexcept {
        if ((mode_ != Mode::parameters) || writing_ || write_pending_ ||
            (command_ != Command::idle) || (error_ == Error::link)) {
            return;
        }
        waiting_ = false;
        chunk_ = 0;
        retry_ = 0;
        assembly_size_ = 0;
        set_error(Error::none);
        folder_only_ = (folder == focus_);
        for (unsigned id{1}; id < parent_.size(); ++id) {
            if (member(static_cast<std::uint8_t>(id)) && (parent_[id] == folder)) {
                invalidate_parameter(static_cast<std::uint8_t>(id));
            }
        }
        if (!(legacy_ && (folder == 0))) {
            invalidate_parameter(folder);
        }
    }

  public:
    [[nodiscard]] bool write(const std::uint8_t id, const std::int64_t value) noexcept {
        if (error_ == Error::link) {
            return false;
        }
        const auto entry = parameter(id);
        if (!entry || (!entry->numeric() && (entry->type != CRSF_TEXT_SELECTION)) ||
            (value < entry->minimum) || (value > entry->maximum)) {
            return reject(Error::malformed, id);
        }
        const unsigned width = entry->type == CRSF_TEXT_SELECTION ? 1U
                               : entry->type == CRSF_FLOAT        ? 4U
                                                                  : 1U << (entry->type / 2U);
        std::array<std::uint8_t, 4> data{};
        const auto raw = static_cast<std::uint32_t>(value);
        for (unsigned i{0}; i < width; ++i) {
            data[i] = static_cast<std::uint8_t>(raw >> ((width - i - 1U) * 8U));
        }
        return queue_write(id, std::span{data}.first(width), false);
    }
    [[nodiscard]] bool write(const std::uint8_t id, const std::string_view value) noexcept {
        if (error_ == Error::link) {
            return false;
        }
        const auto entry = parameter(id);
        if (!entry || (entry->type != CRSF_STRING) || (value.size() > entry->string_limit) ||
            (value.size() >= maximum_value_bytes)) {
            return reject(Error::capacity, id);
        }
        std::array<std::uint8_t, maximum_value_bytes> data{};
        for (std::size_t i{0}; i < value.size(); ++i) {
            if (value[i] == '\0') {
                return reject(Error::malformed, id);
            }
            data[i] = static_cast<std::uint8_t>(value[i]);
        }
        return queue_write(id, std::span{data}.first(value.size() + 1), false);
    }
    [[nodiscard]] bool start_command(const std::uint8_t id, const TimestampUs now = {}) noexcept {
        const auto entry = parameter(id);
        if (error_ == Error::link) {
            return false;
        }
        if (!entry || (entry->type != CRSF_COMMAND) || (command_ != Command::idle)) {
            return reject(Error::malformed, id);
        }
        if ((entry->value == 2) || (entry->value == 3)) {
            waiting_ = false;
            chunk_ = 0;
            retry_ = 0;
            assembly_size_ = 0;
            loading_ = id;
            command_id_ = id;
            command_updated_at_ = now;
            command_polled_at_ = now;
            set_error(Error::none);
            command_poll_interval_ = entry->timeout == 0
                                         ? 250'000_us
                                         : DurationUs{std::uint32_t{entry->timeout} * 100'000U};
            command_ = entry->value == 3 ? Command::confirmation : Command::running;
            return true;
        }
        if (entry->value != 0) {
            return reject(Error::verification, id);
        }
        if (!command_write(id, 1)) {
            return false;
        }
        command_ = Command::starting;
        return true;
    }
    [[nodiscard]] bool confirm_command() noexcept {
        if (error_ == Error::link) {
            return false;
        }
        if (command_ != Command::confirmation) {
            return reject(Error::malformed);
        }
        if (!command_write(command_id_, 4)) {
            return false;
        }
        command_ = Command::starting;
        return true;
    }
    [[nodiscard]] bool cancel_command() noexcept {
        if (error_ == Error::link) {
            return false;
        }
        if (command_ == Command::idle) {
            return reject(Error::malformed);
        }
        if (!command_write(command_id_, 5)) {
            return false;
        }
        command_ = Command::cancelling;
        return true;
    }
    [[nodiscard]] std::uint8_t command_id() const noexcept { return command_id_; }

    void service(const TimestampUs now) noexcept {
        if ((mode_ == Mode::closed) || (error_ == Error::link)) {
            return;
        }
        if ((mode_ == Mode::devices) && ping_sent_ && ((now - ping_at_) >= 1'000'000_us)) {
            ping_sent_ = false;
            for (std::size_t i{0}; i < device_count_;) {
                if ((now - devices_[i].seen) >= 3'000'000_us) {
#ifndef CORETX_LEGACY_RADIO
                    forget_device_tree(devices_[i].address);
#endif
                    devices_[i] = devices_[--device_count_];
                } else {
                    ++i;
                }
            }
            if constexpr (expanded_discovery) {
                if (device_count_ < maximum_devices) {
                    discovery_full_ = false;
                }
            }
        }
        if (waiting_ && ((now - requested_at_) >= timeout())) {
            waiting_ = false;
            // An unacknowledged value write is not sent again; its parameter is read back
            // instead (same timeout and retries as reads) and the reply verifies the value.
            if ((!writing_ || (command_ == Command::idle)) && (retry_ < retries())) {
                ++retry_;
            } else if (!writing_ && (loading_ == 0) && !legacy_ && (total_ >= parameter_ids)) {
                finish_error(Error::capacity);
            } else if (!writing_ && (loading_ == 0) && !legacy_) {
                legacy_ = true;
                legacy_next_ = 1;
                flags_[0] = loaded_flag | CRSF_FOLDER;
                first_[0] = 0;
                chunk_ = 0;
                retry_ = 0;
                assembly_size_ = 0;
            } else {
                const bool written = writing_;
                const auto id = loading_;
                if (!writing_) {
                    flags_[loading_] = failed_flag;
                }
                if (legacy_ && !writing_ && (loading_ == legacy_next_)) {
                    ++legacy_next_;
                }
                writing_ = false;
                command_ = Command::idle;
                chunk_ = 0;
                retry_ = 0;
                assembly_size_ = 0;
                if (written) {
                    refresh_after_write(id);
                }
                set_error(Error::timeout, id);
            }
        }
        if (((command_ == Command::running) || (command_ == Command::cancelling)) && !waiting_ &&
            !write_pending_ && (chunk_ == 0) &&
            ((now - command_polled_at_) >= command_poll_interval_)) {
            if ((now - command_updated_at_) >= 8'000'000_us) {
                set_error(Error::timeout, command_id_);
                command_ = Command::idle;
            } else {
                (void)command_write(command_id_, 6);
            }
        }
    }

    // Called only when the UART DMA is idle; the supplied buffer is then owned by DMA.
    [[nodiscard]] std::size_t next_frame(const TimestampUs now, Frame& frame) noexcept {
        service(now);
        if ((mode_ == Mode::closed) || (error_ == Error::link) || waiting_) {
            return 0;
        }
        if (mode_ == Mode::devices) {
            if (ping_sent_) {
                return 0;
            }
            ping_sent_ = true;
            ping_at_ = now;
            return encode(frame, CRSF_FRAMETYPE_DEVICE_PING, CRSF_ADDRESS_BROADCAST, {});
        }
        if (write_pending_) {
            write_pending_ = false;
            writing_ = true;
            waiting_ = true;
            requested_at_ = now;
            command_polled_at_ = now;
            frame[5] = loading_;
            std::copy_n(write_data_.begin(), write_size_, frame.begin() + 6);
            return encode(frame, CRSF_FRAMETYPE_PARAMETER_WRITE, destination_,
                          std::span{frame}.subspan(5, write_size_ + 1U));
        }
        if (!writing_ && (command_ == Command::idle)) {
            const auto id = (retry_ != 0) || (chunk_ != 0) ? std::uint16_t{loading_} : needed();
            if (id == 0xFFFF) {
                return 0;
            }
            loading_ = static_cast<std::uint8_t>(id);
        } else if ((chunk_ == 0) && ((retry_ == 0) || (command_ != Command::idle))) {
            return 0;
        }
        frame[5] = loading_;
        frame[6] = chunk_;
        waiting_ = true;
        requested_at_ = now;
        return encode(frame, CRSF_FRAMETYPE_PARAMETER_READ, destination_,
                      std::span{frame}.subspan(5, 2));
    }
    [[nodiscard]] std::size_t next_frame_size() const noexcept {
        if ((mode_ == Mode::closed) || (error_ == Error::link) || waiting_) {
            return 0;
        }
        if (mode_ == Mode::devices) {
            return ping_sent_ ? 0 : 6;
        }
        if (write_pending_) {
            return write_size_ + 7U;
        }
        return ((chunk_ != 0) || (retry_ != 0) ||
                (!writing_ && (command_ == Command::idle) && (needed() != 0xFFFF)))
                   ? 8
                   : 0;
    }
    void defer_frame() noexcept {
        waiting_ = false;
        if (mode_ == Mode::devices) {
            ping_sent_ = false;
        } else if (writing_ && (chunk_ == 0) && (retry_ == 0)) {
            // Only a deferred WRITE needs requeuing; verification READs retain their state.
            writing_ = false;
            write_pending_ = true;
        }
    }

    void on_frame(const std::span<const std::uint8_t> frame, const TimestampUs now) noexcept {
        if ((mode_ == Mode::closed) || (error_ == Error::link) || (frame.size() < 6) ||
            ((frame[3] != CRSF_ADDRESS_RADIO_TRANSMITTER) && (frame[3] != CRSF_ADDRESS_BROADCAST))) {
            return;
        }
        const auto data = frame.subspan(5, frame.size() - 6);
        if ((frame[2] == CRSF_FRAMETYPE_DEVICE_INFO) && (mode_ == Mode::devices)) {
            observe_device(frame[4], data, now);
            return;
        }
        const bool command_update = (frame[2] == CRSF_FRAMETYPE_PARAMETER_SETTINGS_ENTRY) &&
                                    (command_ != Command::idle) &&
                                    (command_ != Command::starting) && !write_pending_;
        if ((mode_ != Mode::parameters) || (frame[4] != destination_) || data.empty() ||
            (data[0] != loading_) || (!waiting_ && !command_update)) {
            return;
        }
        if ((frame[2] == CRSF_FRAMETYPE_PARAMETER_WRITE) && writing_ &&
            (command_ == Command::idle)) {
            if ((data.size() != (write_size_ + 1U)) ||
                !std::equal(data.begin() + 1, data.end(), write_data_.begin())) {
                written(Error::verification);
            } else {
                written();
            }
            return;
        }
        if ((frame[2] != CRSF_FRAMETYPE_PARAMETER_SETTINGS_ENTRY) || (data.size() < 2)) {
            return;
        }
        if ((chunk_ != 0) && (data[1] != remaining_)) {
            return;
        }
        const auto payload = data.subspan(2);
        if ((payload.size() > (assembly_.size() - assembly_size_)) ||
            ((chunk_ == 255) && (data[1] != 0))) {
            finish_error(Error::capacity);
            return;
        }
        std::copy(payload.begin(), payload.end(), assembly_.begin() + assembly_size_);
        assembly_size_ = static_cast<std::uint16_t>(assembly_size_ + payload.size());
        waiting_ = false;
        retry_ = 0;
        if (data[1] != 0) {
            ++chunk_;
            remaining_ = static_cast<std::uint8_t>(data[1] - 1U);
            return;
        }
        const auto bytes = std::span{assembly_}.first(assembly_size_);
        if ((bytes.size() >= 2) && ((bytes[1] & CRSF_FIELD_TYPE_MASK) == CRSF_OUT_OF_RANGE) &&
            !writing_ && ((loading_ == 0) || legacy_)) {
            if ((loading_ != 0) && (member(loading_) || (loading_ == focus_))) {
                finish_error(Error::malformed);
                return;
            }
            if (total_ >= parameter_ids) {
                finish_error(Error::capacity);
                return;
            }
            flags_[0] = loaded_flag | CRSF_FOLDER;
            legacy_next_ = loading_ == 0 ? 1U : std::uint16_t{total_} + 1U;
            legacy_ = true;
            chunk_ = 0;
            assembly_size_ = 0;
            return;
        }
        const auto entry = parse(bytes, legacy_);
        if (!entry) {
            finish_error(Error::malformed);
            return;
        }
        if (writing_ || command_update) {
            if (command_ != Command::idle) {
                if (entry->type != CRSF_COMMAND) {
                    finish_error(Error::verification);
                    return;
                }
                command_status(*entry, bytes, now);
            } else {
                // Older ELRS/TBS implementations acknowledge values with a full entry.
                if (!matches_write(*entry)) {
                    written(Error::verification);
                    return;
                }
                written();
            }
            return;
        }
        if ((loading_ == 0) && (entry->type != CRSF_FOLDER)) {
            finish_error(Error::malformed);
            return;
        }
        if (!legacy_ && (loading_ != 0) &&
            ((entry->parent == loading_) || (entry->parent == 0xFF))) {
            finish_error(Error::malformed);
            return;
        }
        if ((!legacy_ && (loading_ != 0) && (entry->parent >= parameter_ids)) ||
            std::any_of(entry->children.begin(), entry->children.end(),
                        [](const auto child) { return child >= parameter_ids; })) {
            finish_error(Error::capacity);
            return;
        }
        if (legacy_) {
            const auto parent = entry->parent == 0xFF ? std::uint8_t{0} : entry->parent;
            if ((parent == loading_) || (parent > total_)) {
                finish_error(Error::malformed);
                return;
            }
            for (unsigned ancestor{parent}, depth{0}; ancestor != 0; ++depth) {
                if ((ancestor == loading_) || (depth == 255)) {
                    finish_error(Error::malformed);
                    return;
                }
                ancestor = parent_[ancestor];
            }
            parent_[loading_] = parent;
            append_child(parent, loading_);
            if (loading_ == legacy_next_) {
                ++legacy_next_;
            }
        } else if ((loading_ != 0) && member(loading_) && (entry->parent != parent_[loading_])) {
            finish_error(Error::malformed);
            return;
        }
        if ((loading_ != 0) && !member(loading_)) {
            parent_[loading_] = entry->parent;
        }
        if (entry->type == CRSF_FOLDER) {
            if (!set_children(loading_, entry->children)) {
                finish_error(Error::malformed);
                return;
            }
            enqueue(loading_);
        }
        flags_[loading_] =
            static_cast<std::uint8_t>(loaded_flag | (entry->hidden ? hidden_flag : 0U) |
                                      (entry->type < 31 ? entry->type : 31));
        if (!cache(loading_, bytes, *entry)) {
            finish_error(Error::capacity);
            return;
        }
        if (!entry->editable() && (entry->type != CRSF_INFO) && (entry->type != CRSF_FOLDER) &&
            (entry->type != CRSF_COMMAND)) {
            set_error(Error::unsupported, loading_);
        }
        chunk_ = 0;
        assembly_size_ = 0;
        window(window_first_);
    }

  private:
    struct Slot {
        std::uint16_t offset{};
        std::uint16_t length{};
        std::uint8_t id{};
#ifndef CORETX_LEGACY_RADIO
        std::uint8_t owner{};
#endif
    };
#ifndef CORETX_LEGACY_RADIO
    // A full cache gives each wire ID its own fixed-size block, so nothing needs to be evicted.
    static constexpr bool direct_cache =
        !routed_cache && cache_slots >= parameter_ids &&
        cache_bytes >= parameter_ids * maximum_parameter_bytes;
    using PoolSize = std::conditional_t<(cache_bytes == 65'536), std::uint32_t, std::uint16_t>;
    struct TreeState {
        std::array<std::uint8_t, parameter_ids> parent, first, next, flags, queue;
        std::array<std::uint8_t, (parameter_ids + 7) / 8> members;
        std::uint16_t queue_head, queue_size, legacy_next;
        bool legacy;
    };
    struct SavedTree : TreeState {
        std::array<std::uint8_t, 4096> definitions;
        std::uint16_t bytes;
        std::uint8_t address;
        bool valid;
    };
    struct RoutedTree : TreeState {
        Device device;
        std::size_t link;
        std::uint32_t use;
        bool valid, stale, complete;
    };
    inline static constexpr std::uint8_t no_owner = 0;

    void save_metadata(TreeState& tree) noexcept {
        tree.parent = parent_;
        tree.first = first_;
        tree.next = next_;
        tree.flags = flags_;
        tree.queue = queue_;
        tree.members = members_;
        tree.queue_head = queue_head_;
        tree.queue_size = queue_size_;
        tree.legacy_next = legacy_next_;
        tree.legacy = legacy_;
    }
    void restore_metadata(const TreeState& tree) noexcept {
        parent_ = tree.parent;
        first_ = tree.first;
        next_ = tree.next;
        flags_ = tree.flags;
        queue_ = tree.queue;
        members_ = tree.members;
        queue_head_ = tree.queue_head;
        queue_size_ = tree.queue_size;
        legacy_next_ = tree.legacy_next;
        legacy_ = tree.legacy;
    }
    [[nodiscard]] std::uint8_t routed_index(const Device& device,
                                          const std::size_t link) const noexcept {
        for (std::size_t i{}; i < routed_trees_.size(); ++i) {
            const auto& tree = routed_trees_[i];
            if (tree.valid && tree.link == link && tree.device.same_identity(device)) {
                return static_cast<std::uint8_t>(i + 1U);
            }
        }
        return no_owner;
    }
    [[nodiscard]] std::uint8_t reserve_routed(const Device& device, const std::size_t link) noexcept {
        std::size_t victim{};
        bool free{};
        for (std::size_t i{}; i < routed_trees_.size(); ++i) {
            const auto& tree = routed_trees_[i];
            if (tree.valid && tree.link == link && tree.device.address == device.address) {
                victim = i;
                break;
            }
            if (!tree.valid || (!free &&
                cache_clock_ - tree.use > cache_clock_ - routed_trees_[victim].use)) {
                victim = i;
                free = !tree.valid;
            }
        }
        auto& tree = routed_trees_[victim];
        tree.device = device;
        tree.link = link;
        tree.valid = true;
        tree.stale = false;
        tree.complete = false;
        return static_cast<std::uint8_t>(victim + 1U);
    }
    void save_routed() noexcept {
        if constexpr (routed_cache) {
            if (routed_owner_ != no_owner) {
                auto& tree = routed_trees_[routed_owner_ - 1U];
                tree.stale = tree.stale || pending_write() || command_ != Command::idle;
                save_metadata(tree);
                tree.complete = !waiting_ && chunk_ == 0 && !pending_write() &&
                                command_ == Command::idle && !tree.stale && tree_missing() == 0xFFFF;
                tree.use = ++cache_clock_;
                activate_routed_owner(no_owner);
            }
        }
    }
    void validate_routed() noexcept {
        for (auto& f : flags_) {
            f = static_cast<std::uint8_t>(f & ~loaded_flag);
        }
        if (legacy_) {
            flags_[0] = loaded_flag | CRSF_FOLDER;
            legacy_next_ = 1;
        }
        auto& tree = routed_trees_[routed_owner_ - 1U];
        tree.stale = false;
        tree.complete = false;
    }
    [[nodiscard]] bool owned(const Slot& slot) const noexcept {
        return !routed_cache || slot.owner == routed_owner_;
    }

    void activate_routed_owner(const std::uint8_t owner) noexcept {
        routed_owner_ = owner;
        slot_by_id_.fill(0);
        for (std::size_t i{}; i < slots_.size(); ++i) {
            if (slots_[i].length != 0 && owned(slots_[i])) {
                slot_by_id_[slots_[i].id] = static_cast<std::uint16_t>(i + 1U);
            }
        }
    }

    void forget_device_trees() noexcept {
        active_tree_ = false;
        for (auto& tree : saved_trees_) {
            tree.valid = false;
        }
    }
    void forget_device_tree(const std::uint8_t address) noexcept {
        if (destination_ == address) {
            active_tree_ = false;
        }
        for (auto& tree : saved_trees_) {
            if (tree.valid && tree.address == address) {
                tree.valid = false;
            }
        }
    }
    void save_device_tree() noexcept {
        if constexpr (direct_cache) {
            auto free = std::find_if(saved_trees_.begin(), saved_trees_.end(),
                                     [](const SavedTree& tree) { return !tree.valid; });
            if (free == saved_trees_.end()) {
                free = saved_trees_.begin();
            }
            auto& tree = *free;
            save_metadata(tree);
            tree.address = destination_;
            tree.valid = true;
            // Save compact records in ID order, prioritizing the root and early parameters.
            std::size_t used{};
            for (const auto& slot : slots_) {
                const auto length = slot.length;
                if (length == 0 || used + length + 2U > tree.definitions.size()) {
                    continue;
                }
                tree.definitions[used++] = slot.id;
                tree.definitions[used++] = static_cast<std::uint8_t>(length - 1U);
                std::copy_n(pool().begin() + slot.offset, length,
                            tree.definitions.begin() + static_cast<std::ptrdiff_t>(used));
                used += length;
            }
            tree.bytes = static_cast<std::uint16_t>(used);
        }
    }
    void restore_device_tree() noexcept {
        if constexpr (direct_cache) {
            const auto saved = std::find_if(saved_trees_.begin(), saved_trees_.end(),
                                            [this](const SavedTree& tree) {
                                                return tree.valid && tree.address == destination_;
                                            });
            if (saved == saved_trees_.end()) {
                return;
            }
            auto& tree = *saved;
            restore_metadata(tree);
            for (std::size_t used{}; used < tree.bytes;) {
                const auto id = tree.definitions[used++];
                const auto length = static_cast<std::uint16_t>(tree.definitions[used++] + 1U);
                const auto offset = static_cast<std::uint16_t>(id * maximum_parameter_bytes);
                std::copy_n(tree.definitions.begin() + static_cast<std::ptrdiff_t>(used), length,
                            pool().begin() + offset);
                slots_[id] = {offset, length, id};
                used += length;
            }
            tree.valid = false;
            window(0);
        }
    }
    [[nodiscard]] const Slot* cached_slot(const std::uint8_t id) const noexcept {
        if constexpr (direct_cache) {
            return (id < parameter_ids && slots_[id].length != 0) ? &slots_[id] : nullptr;
        }
        if constexpr (routed_cache) {
            const auto index = id < parameter_ids ? slot_by_id_[id] : 0U;
            return index != 0 ? &slots_[index - 1U] : nullptr;
        }
        for (const auto& slot : slots_) {
            if (slot.length != 0 && slot.id == id && owned(slot)) {
                return &slot;
            }
        }
        return nullptr;
    }
#endif
    inline static constexpr std::uint8_t loaded_flag = 0x20;
    inline static constexpr std::uint8_t hidden_flag = 0x40;
    inline static constexpr std::uint8_t failed_flag = loaded_flag | 31;

    void set_error(const Error error, const std::optional<std::uint8_t> parameter = {}) noexcept {
        error_ = error;
        error_parameter_ = error == Error::none ? std::nullopt : parameter;
    }
    [[nodiscard]] bool reject(const Error error,
                              const std::optional<std::uint8_t> parameter = {}) noexcept {
        set_error(error, parameter);
        return false;
    }
    // Parameter read timeouts. Only the TX module answers over the wire: 0.5 s per request,
    // 3 requests. Every other device (receiver, ...) answers over the RF link, where replies wait
    // for telemetry slots and are often lost: each request is repeated after
    // Limits::remote_timeout_ms (firmware: CORETX_CRSF_REMOTE_TIMEOUT_MS, default 1 s), up to
    // Limits::remote_retries times (CORETX_CRSF_REMOTE_RETRIES, default 9), so a missing reply is
    // reported only after 10 unanswered requests (10 s).
    // Late replies to an earlier request are still accepted. Writes are never repeated: a missing
    // write acknowledgement starts read-backs of the parameter with the same timeout and retries,
    // and the read value must match the written one.
    [[nodiscard]] bool remote() const noexcept {
        return destination_ != CRSF_ADDRESS_CRSF_TRANSMITTER;
    }
    [[nodiscard]] DurationUs timeout() const noexcept {
        return remote() ? DurationUs{L.remote_timeout_ms * 1'000U} : 500'000_us;
    }
    [[nodiscard]] std::uint8_t retries() const noexcept {
        return remote() ? L.remote_retries : std::uint8_t{2};
    }
    void reset_tree() noexcept {
        folder_only_ = false;
        flags_.fill(0);
        first_.fill(0);
        next_.fill(0);
        parent_.fill(0);
        members_.fill(0);
#ifndef CORETX_LEGACY_RADIO
        if constexpr (routed_cache) {
            for (std::size_t i{}; i < slots_.size(); ++i) {
                if (owned(slots_[i])) {
                    evict(i);
                }
            }
        } else
#endif
        {
            slots_.fill({});
            pool_size_ = 0;
        }
        pinned_ = 0;
        window_.fill(0);
        queue_head_ = 0;
        queue_size_ = 0;
        window_first_ = 0;
        waiting_ = false;
        retry_ = 0;
        chunk_ = 0;
        assembly_size_ = 0;
        set_error(Error::none);
        if (legacy_) {
            flags_[0] = loaded_flag | CRSF_FOLDER;
            legacy_next_ = 1;
        }
        enqueue(0);
    }
    [[nodiscard]] bool member(const std::uint8_t id) const noexcept {
        return (members_[id / 8U] & (1U << (id % 8U))) != 0;
    }
    void mark_member(const std::uint8_t id) noexcept {
        members_[id / 8U] |= static_cast<std::uint8_t>(1U << (id % 8U));
    }
    void append_child(const std::uint8_t folder, const std::uint8_t id) noexcept {
        if (member(id)) {
            return;
        }
        mark_member(id);
        if (first_[folder] == 0) {
            first_[folder] = id;
        } else {
            auto last = first_[folder];
            for (unsigned visited{0}; (next_[last] != 0) && (visited < 255); ++visited) {
                last = next_[last];
            }
            next_[last] = id;
        }
    }
    [[nodiscard]] bool set_children(const std::uint8_t folder,
                                    const std::span<const std::uint8_t> children) noexcept {
        std::array<std::uint8_t, (parameter_ids + 7) / 8> seen{};
        for (const auto child : children) {
            if ((child == 0) || (child >= parameter_ids) || (child == folder) ||
                ((seen[child / 8U] & (1U << (child % 8U))) != 0) ||
                (member(child) && (parent_[child] != folder))) {
                return false;
            }
            seen[child / 8U] |= static_cast<std::uint8_t>(1U << (child % 8U));
            auto ancestor = folder;
            for (unsigned depth{0}; ancestor != 0; ++depth) {
                if ((ancestor == child) || (depth == 255)) {
                    return false;
                }
                if constexpr (parameter_ids < 32) {
                    if (ancestor >= parameter_ids) {
                        return false;
                    }
                }
                ancestor = parent_[ancestor];
            }
        }
        if (!legacy_) {
#ifndef CORETX_LEGACY_RADIO
            if constexpr (routed_cache) {
                if (routed_owner_ != no_owner) {
                    prune_children(folder, seen);
                }
            }
#endif
            first_[folder] = 0;
            std::uint8_t previous{};
            for (const auto child : children) {
                if (folder_only_ && (folder == focus_)) {
                    invalidate_parameter(child);
                }
                mark_member(child);
                parent_[child] = folder;
                if (previous == 0) {
                    first_[folder] = child;
                } else {
                    next_[previous] = child;
                }
                next_[child] = 0;
                previous = child;
            }
        }
        return true;
    }
#ifndef CORETX_LEGACY_RADIO
    void prune_children(const std::uint8_t folder,
                        const std::array<std::uint8_t, (parameter_ids + 7) / 8>& seen) noexcept {
        std::array<bool, parameter_ids> removed{};
        bool any{};
        for (auto id = first_[folder]; id != 0; id = next_[id]) {
            if ((seen[id / 8U] & (1U << (id % 8U))) == 0) {
                removed[id] = true;
                any = true;
            }
        }
        if (!any) {
            return;
        }
        for (std::size_t id{1}; id < parameter_ids; ++id) {
            if (!member(static_cast<std::uint8_t>(id))) {
                continue;
            }
            for (auto current = static_cast<std::uint8_t>(id); current != 0;
                 current = parent_[current]) {
                if (removed[current]) {
                    invalidate_parameter(static_cast<std::uint8_t>(id));
                    flags_[id] = 0;
                    members_[id / 8U] &= static_cast<std::uint8_t>(~(1U << (id % 8U)));
                    first_[id] = next_[id] = 0;
                    break;
                }
            }
        }
        std::uint16_t size{};
        for (std::size_t i{}; i < queue_size_; ++i) {
            const auto id = queue_[(queue_head_ + i) % queue_.size()];
            if (id == 0 || member(id)) {
                queue_[(queue_head_ + size++) % queue_.size()] = id;
            }
        }
        queue_size_ = size;
    }
#endif
    void enqueue(const std::uint8_t id) noexcept {
        for (unsigned i{0}; i < queue_size_; ++i) {
            if (queue_[(queue_head_ + i) % queue_.size()] == id) {
                return;
            }
        }
        if (queue_size_ == queue_.size()) {
            set_error(Error::capacity, id);
            return;
        }
        queue_[(queue_head_ + queue_size_) % queue_.size()] = id;
        ++queue_size_;
    }
    [[nodiscard]] std::uint16_t missing(const std::uint8_t folder) const noexcept {
        if ((flags_[folder] & loaded_flag) == 0) {
            return folder;
        }
        if ((flags_[folder] & 31U) != CRSF_FOLDER) {
            return 0xFFFF;
        }
        for (unsigned id{first_[folder]}, visited{0}; (id != 0) && (visited < 255);
             id = next_[id], ++visited) {
            if ((flags_[id] & loaded_flag) == 0) {
                return static_cast<std::uint16_t>(id);
            }
        }
        return 0xFFFF;
    }
    [[nodiscard]] std::uint16_t tree_missing() const noexcept {
        if (legacy_ && legacy_next_ <= total_) {
            return legacy_next_;
        }
        for (unsigned i{0}; i < queue_size_; ++i) {
            const auto folder = queue_[(queue_head_ + i) % queue_.size()];
            if (folder == 0 || member(folder)) {
                if (const auto id = missing(folder); id != 0xFFFF) {
                    return id;
                }
            }
        }
        return 0xFFFF;
    }
    [[nodiscard]] std::uint16_t needed() const noexcept {
        if ((mode_ != Mode::parameters) || writing_ || write_pending_ ||
            (command_ != Command::idle)) {
            return 0xFFFF;
        }
#ifndef CORETX_LEGACY_RADIO
        if constexpr (routed_cache) {
            if (prefetch_) {
                return tree_missing();
            }
        }
#endif
        if ((flags_[focus_] & loaded_flag) == 0) {
            return focus_;
        }
#ifdef CORETX_LEGACY_RADIO
        if (!failed(focus_) && !(legacy_ && (focus_ == 0)) && !parameter(focus_)) {
#else
        if (!failed(focus_) && !(legacy_ && (focus_ == 0)) && !cached_slot(focus_)) {
#endif
            return focus_;
        }
        for (const auto id : window_) {
#ifdef CORETX_LEGACY_RADIO
            if ((id != 0) && !failed(id) && !parameter(id)) {
#else
            if ((id != 0) && !failed(id) && !cached_slot(id)) {
#endif
                return id;
            }
        }
        if (const auto id = missing(focus_); id != 0xFFFF) {
            return id;
        }
        if (folder_only_) {
            return 0xFFFF;
        }
        return tree_missing();
    }
    [[nodiscard]] bool protected_slot(const std::uint8_t id) const noexcept {
        return (id == focus_) || ((id == command_id_) && (command_ != Command::idle)) ||
               ((pinned_ != 0) && (id == pinned_)) ||
               (std::find(window_.begin(), window_.end(), id) != window_.end());
    }
    void evict(const std::size_t index) noexcept {
        const auto removed = slots_[index];
        if (removed.length == 0) {
            return;
        }
#ifdef CORETX_LEGACY_RADIO
        std::move(pool().begin() + removed.offset + removed.length, pool().begin() + pool_size_,
#else
        std::move(pool().begin() + removed.offset + removed.length,
                  pool().begin() + static_cast<std::ptrdiff_t>(pool_size_),
#endif
                  pool().begin() + removed.offset);
#ifdef CORETX_LEGACY_RADIO
        pool_size_ = static_cast<std::uint16_t>(pool_size_ - removed.length);
#else
        pool_size_ = static_cast<PoolSize>(pool_size_ - removed.length);
#endif
        for (auto& slot : slots_) {
            if (slot.offset > removed.offset) {
                slot.offset = static_cast<std::uint16_t>(slot.offset - removed.length);
            }
        }
        slots_[index] = {};
#ifndef CORETX_LEGACY_RADIO
        if constexpr (routed_cache) {
            if (owned(removed)) {
                slot_by_id_[removed.id] = 0;
            }
            slot_use_[index] = 0;
        }
#endif
    }
    void invalidate_parameter(const std::uint8_t id) noexcept {
        flags_[id] = static_cast<std::uint8_t>(flags_[id] & ~loaded_flag);
#ifndef CORETX_LEGACY_RADIO
        if constexpr (direct_cache) {
            slots_[id] = {};
            return;
        }
        if constexpr (routed_cache) {
            if (const auto* slot = cached_slot(id)) {
                evict(static_cast<std::size_t>(slot - slots_.data()));
            }
            return;
        }
#endif
        for (std::size_t i{0}; i < slots_.size(); ++i) {
            if ((slots_[i].length != 0) && (slots_[i].id == id)
#ifndef CORETX_LEGACY_RADIO
                && owned(slots_[i])
#endif
            ) {
                evict(i);
            }
        }
    }
#ifdef CORETX_LEGACY_RADIO
    [[nodiscard]] bool cache(const std::uint8_t id, const std::span<const std::uint8_t> bytes,
                             const Parameter& entry) noexcept {
        const auto size = entry.type == CRSF_FOLDER
                              ? std::min(entry.name.size(), std::size_t{32}) + 4
                              : bytes.size();
        if ((entry.type != CRSF_FOLDER) && (size > maximum_parameter_bytes)) {
            return false;
        }
#else
    [[nodiscard]] std::size_t reserve_packed_slot(const std::uint8_t id,
                                                  const std::size_t size) noexcept {
#endif
        for (std::size_t i{0}; i < slots_.size(); ++i) {
            if ((slots_[i].length != 0) && (slots_[i].id == id)
#ifndef CORETX_LEGACY_RADIO
                && owned(slots_[i])
#endif
            ) {
                evict(i);
            }
        }
        std::size_t free = slots_.size();
        while (true) {
            for (std::size_t i{0}; i < slots_.size(); ++i) {
                if (slots_[i].length == 0) {
                    free = i;
                    break;
                }
            }
            if ((free != slots_.size()) && (size <= (cache_bytes - pool_size_))) {
#ifdef CORETX_LEGACY_RADIO
                break;
#else
                return free;
#endif
            }
            bool removed{};
#ifndef CORETX_LEGACY_RADIO
            if constexpr (routed_cache) {
                auto oldest = slots_.size();
                for (std::size_t i{}; i < slots_.size(); ++i) {
                    const auto& slot = slots_[i];
                    if (slot.length && (!owned(slot) || !protected_slot(slot.id)) &&
                        (oldest == slots_.size() ||
                         cache_clock_ - slot_use_[i] > cache_clock_ - slot_use_[oldest])) {
                        oldest = i;
                    }
                }
                if (oldest != slots_.size()) {
                    evict(oldest);
                    removed = true;
                }
            } else
#endif
            {
            for (std::size_t i{0}; i < slots_.size(); ++i) {
                const auto candidate = (victim_ + i) % slots_.size();
                if ((slots_[candidate].length != 0) && !protected_slot(slots_[candidate].id)) {
                    evict(candidate);
                    victim_ = static_cast<std::uint8_t>((candidate + 1) % slots_.size());
                    removed = true;
                    break;
                }
            }
            }
            if (!removed) {
#ifndef CORETX_LEGACY_RADIO
                return slots_.size();
            }
        }
    }
    [[nodiscard]] bool cache(const std::uint8_t id, const std::span<const std::uint8_t> bytes,
                             const Parameter& entry) noexcept {
        const auto size = entry.type == CRSF_FOLDER
                              ? std::min(entry.name.size(), std::size_t{32}) + 4
                              : bytes.size();
        if (size > maximum_parameter_bytes) {
            return false;
        }
        std::size_t slot{id};
        std::size_t offset = id * maximum_parameter_bytes;
        if constexpr (!direct_cache) {
            slot = reserve_packed_slot(id, size);
            if (slot == slots_.size()) {
#endif
                return false;
            }
#ifndef CORETX_LEGACY_RADIO
            offset = pool_size_;
            pool_size_ = static_cast<PoolSize>(pool_size_ + size);
#endif
        }
#ifdef CORETX_LEGACY_RADIO
        auto output = pool().begin() + pool_size_;
#else
        auto output = pool().begin() + static_cast<std::ptrdiff_t>(offset);
#endif
        if (entry.type == CRSF_FOLDER) {
            *output++ = entry.parent;
            *output++ =
                static_cast<std::uint8_t>(entry.type | (entry.hidden ? CRSF_FIELD_HIDDEN : 0));
            for (std::size_t i{0}; i < (size - 4); ++i) {
                *output++ = static_cast<std::uint8_t>(entry.name[i]);
            }
            *output++ = 0;
            *output = 0xFF;
        } else {
            std::copy(bytes.begin(), bytes.end(), output);
        }
#ifdef CORETX_LEGACY_RADIO
        slots_[free] = {pool_size_, static_cast<std::uint16_t>(size), id};
        pool_size_ = static_cast<std::uint16_t>(pool_size_ + size);
#else
        slots_[slot] = {static_cast<std::uint16_t>(offset), static_cast<std::uint16_t>(size), id};
        if constexpr (routed_cache) {
            slots_[slot].owner = routed_owner_;
            slot_by_id_[id] = static_cast<std::uint16_t>(slot + 1U);
            slot_use_[slot] = ++cache_clock_;
        }
#endif
        return true;
    }
    [[nodiscard]] bool queue_write(const std::uint8_t id, const std::span<const std::uint8_t> bytes,
                                   const bool command) noexcept {
        if (error_ == Error::link) {
            return false;
        }
        if ((mode_ != Mode::parameters) || writing_ || write_pending_ ||
            (!command && (command_ != Command::idle))) {
            return reject(Error::verification, id);
        }
#ifndef CORETX_LEGACY_RADIO
        if constexpr (routed_cache) {
            if (routed_owner_ != no_owner &&
                ((flags_[id] & loaded_flag) == 0 || failed(id) ||
                 routed_trees_[routed_owner_ - 1U].stale)) {
                return reject(Error::verification, id);
            }
        }
#endif
        waiting_ = false;
        loading_ = id;
        assembly_size_ = 0;
        chunk_ = 0;
        retry_ = 0;
        std::copy(bytes.begin(), bytes.end(), write_data_.begin());
        write_size_ = static_cast<std::uint8_t>(bytes.size());
        write_pending_ = true;
        set_error(Error::none);
        return true;
    }
    [[nodiscard]] bool command_write(const std::uint8_t id, const std::uint8_t value) noexcept {
        if (value == 5) {
            waiting_ = false;
            writing_ = false;
            write_pending_ = false;
        }
        const std::array data{value};
        if (!queue_write(id, data, true)) {
            return false;
        }
        command_id_ = id;
        return true;
    }
    [[nodiscard]] bool matches_write(const Parameter& entry) const noexcept {
        if (entry.type == CRSF_STRING) {
            if ((entry.text.size() + 1) != write_size_) {
                return false;
            }
            for (std::size_t i{0}; i < entry.text.size(); ++i) {
                if (static_cast<std::uint8_t>(entry.text[i]) != write_data_[i]) {
                    return false;
                }
            }
            return true;
        }
        if (!entry.numeric() && (entry.type != CRSF_TEXT_SELECTION)) {
            return false;
        }
        std::uint32_t value{};
        for (unsigned i{0}; i < write_size_; ++i) {
            value = (value << 8) | write_data_[i];
        }
        const auto decoded =
            (entry.type == CRSF_FLOAT) || ((entry.type <= CRSF_INT32) && ((entry.type & 1U) != 0))
                ? detail::signed_integer(value, write_size_)
                : std::int64_t{value};
        return decoded == entry.value;
    }
    void written(const Error error = Error::none) noexcept {
        const auto id = loading_;
        writing_ = false;
        waiting_ = false;
        refresh_after_write(id);
        set_error(error, id);
    }
    void refresh_after_write(const std::uint8_t id) noexcept {
#ifndef CORETX_LEGACY_RADIO
        if constexpr (routed_cache) {
            if (routed_owner_ != no_owner) {
                invalidate_folder(parent_[id]);
                return;
            }
        }
#else
        (void)id;
#endif
        refresh();
    }
    void command_status(const Parameter& entry, const std::span<const std::uint8_t> bytes,
                        const TimestampUs now) noexcept {
        writing_ = false;
        chunk_ = 0;
        assembly_size_ = 0;
        if (!cache(loading_, bytes, entry)) {
            finish_error(Error::capacity);
            return;
        }
        command_updated_at_ = now;
        command_poll_interval_ =
            entry.timeout == 0 ? 250'000_us : DurationUs{std::uint32_t{entry.timeout} * 100'000U};
        if (entry.value == 3) {
            command_ = Command::confirmation;
        } else if (entry.value == 2) {
            command_ = command_ == Command::cancelling ? Command::cancelling : Command::running;
        } else if (entry.value == 0) {
            command_ = Command::idle;
            refresh();
        } else {
            finish_error(Error::malformed);
        }
    }
    void finish_error(const Error error) noexcept {
        set_error(error, loading_);
        flags_[loading_] = failed_flag;
        waiting_ = false;
        writing_ = false;
        command_ = Command::idle;
        chunk_ = 0;
        retry_ = 0;
        assembly_size_ = 0;
        if (legacy_ && (loading_ == legacy_next_)) {
            ++legacy_next_;
        }
    }
    void observe_device(const std::uint8_t address, const std::span<const std::uint8_t> bytes,
                        const TimestampUs now) noexcept {
        detail::Reader reader{bytes};
        const auto name = reader.text();
        if (!reader.valid() ||
            ((bytes.size() - reader.position()) < DEVICE_INFORMATION_FIXED_PAYLOAD_LENGTH) ||
            (address == CRSF_ADDRESS_BROADCAST) || (address == CRSF_ADDRESS_RADIO_TRANSMITTER)) {
            set_error(Error::malformed);
            return;
        }
        std::size_t slot{};
        while ((slot < device_count_) && (devices_[slot].address != address))
            ++slot;
#ifndef CORETX_LEGACY_RADIO
        const auto identity = bytes.subspan(reader.position(), 12);
        const auto parameters = bytes[reader.position() + 12];
        const auto visible_name = name.substr(0, devices_.front().name.size());
#endif
        if (slot == device_count_) {
            if (device_count_ == devices_.size()) {
                if constexpr (expanded_discovery) {
                    discovery_full_ = true;
                } else {
                    set_error(Error::capacity);
                }
                return;
            }
            ++device_count_;
#ifndef CORETX_LEGACY_RADIO
        } else if (const auto& previous = devices_[slot];
                   previous.parameters != parameters ||
                   !std::ranges::equal(previous.identity, identity) ||
                   std::string_view{previous.name.data(), previous.name_length} != visible_name) {
            forget_device_tree(address);
#endif
        }
        auto& device = devices_[slot];
        device.address = address;
#ifdef CORETX_LEGACY_RADIO
        device.parameters = bytes[reader.position() + 12];
#else
        device.parameters = parameters;
        std::copy(identity.begin(), identity.end(), device.identity.begin());
#endif
        device.seen = now;
#ifdef CORETX_LEGACY_RADIO
        device.name_length = static_cast<std::uint8_t>(std::min(name.size(), device.name.size()));
        std::copy_n(name.begin(), device.name_length, device.name.begin());
#else
        device.name_length = static_cast<std::uint8_t>(visible_name.size());
        std::copy(visible_name.begin(), visible_name.end(), device.name.begin());
#endif
    }
    [[nodiscard]] static std::size_t encode(Frame& frame, const std::uint8_t type,
                                            const std::uint8_t destination,
                                            const std::span<const std::uint8_t> payload) noexcept {
        const auto size = payload.size() + 6;
        frame[0] = CRSF_ADDRESS_CRSF_TRANSMITTER;
        frame[1] = static_cast<std::uint8_t>(size - 2);
        frame[2] = type;
        frame[3] = destination;
        frame[4] = CRSF_ADDRESS_RADIO_TRANSMITTER;
        if (payload.data() != (frame.data() + 5)) {
            std::copy(payload.begin(), payload.end(), frame.begin() + 5);
        }
        frame[size - 1] = crc8(std::span{frame}.subspan(2, size - 3));
        return size;
    }

    // Complete tree metadata survives cache eviction; links are indexed by wire parameter ID.
    std::array<std::uint8_t, parameter_ids> parent_{}; // Parent folder ID; 0 denotes the root.
    std::array<std::uint8_t, parameter_ids> first_{};  // First child ID; 0: empty child list.
    std::array<std::uint8_t, parameter_ids> next_{};   // Next sibling ID in device order; 0 ends.
    // Type and loaded/hidden/failed state; loaded does not imply a resident cache entry.
    std::array<std::uint8_t, parameter_ids> flags_{};
    // Folder IDs in BFS discovery order; completed entries remain here but are skipped.
    std::array<std::uint8_t, parameter_ids> queue_{};
    // One bit per ID: already linked into the tree, independently of its loading state.
    std::array<std::uint8_t, (parameter_ids + 7) / 8> members_{};
    // Cache directory: parameter ID, byte offset and length within pool_.
    std::array<Slot, cache_slots> slots_{};
    // Evictable raw definitions; folder child lists live in the tree links instead.
    using Pool = std::array<std::uint8_t, cache_bytes>;
    // Compare template arguments as types; GCC ASan can reject static address comparisons.
    static constexpr bool local_pool =
        std::is_same_v<std::integral_constant<Pool*, ExternalPool>,
                       std::integral_constant<Pool*, nullptr>>;
    struct NoLocalPool {};
    [[no_unique_address]] std::conditional_t<local_pool, Pool, NoLocalPool> pool_{};
    constexpr Pool& pool() noexcept {
        if constexpr (local_pool) {
            return pool_;
        } else {
            return *ExternalPool;
        }
    }
    constexpr const Pool& pool() const noexcept {
        if constexpr (local_pool) {
            return pool_;
        } else {
            return *ExternalPool;
        }
    }
#ifndef CORETX_LEGACY_RADIO
    // Saved parameter trees have their own RAM budget, independent of discovery.
    std::array<SavedTree, direct_cache ? 4 : 0> saved_trees_{};
    std::array<RoutedTree, routed_cache ? L.cache_devices : 0> routed_trees_{};
    std::array<std::uint32_t, routed_cache ? cache_slots : 0> slot_use_{};
    // One-based packed slot indices for the active owner; compaction only moves payloads.
    std::array<std::uint16_t, routed_cache ? parameter_ids : 0> slot_by_id_{};
    std::uint32_t cache_clock_{};
    std::uint8_t routed_owner_{no_owner};
    bool prefetch_{};
#endif
    // Reassembles one parameter response from its CRSF chunks before parsing/caching.
    std::array<std::uint8_t, maximum_chunks_bytes> assembly_{};
    // Write value/command payload retained for transmission and value acknowledgement checks.
    std::array<std::uint8_t, maximum_value_bytes> write_data_{};
    // Bounded discovery list, including names, addresses and device-information timestamps.
    std::array<Device, maximum_devices> devices_{};
    // Visible parameter IDs: prioritized for loading and protected from cache eviction.
    std::array<std::uint8_t, visible_rows> window_{};
    TimestampUs requested_at_{};
    TimestampUs ping_at_{};
    TimestampUs command_updated_at_{};
    TimestampUs command_polled_at_{};
    DurationUs command_poll_interval_{};
    std::uint16_t queue_head_{};
    std::uint16_t queue_size_{};
#ifdef CORETX_LEGACY_RADIO
    std::uint16_t pool_size_{};
#else
    PoolSize pool_size_{};
#endif
    std::uint16_t assembly_size_{};
    std::uint16_t legacy_next_{};
    std::uint8_t window_first_{};
    std::uint8_t destination_{};
    std::uint8_t device_count_{};
    bool discovery_full_{};
    std::uint8_t focus_{};
    std::uint8_t total_{};
    std::uint8_t loading_{};
    std::uint8_t chunk_{};
    std::uint8_t remaining_{};
    std::uint8_t retry_{};
    std::uint8_t write_size_{};
    std::uint8_t victim_{};
    std::uint8_t command_id_{};
    std::uint8_t pinned_{};
    Mode mode_{};
    Mode suspended_mode_{};
    Error error_{};
    std::optional<std::uint8_t> error_parameter_{};
    Command command_{};
    bool legacy_{};
    bool folder_only_{};
#ifndef CORETX_LEGACY_RADIO
    bool active_tree_{};
#endif
    bool ping_sent_{};
    bool waiting_{};
    bool writing_{};
    bool write_pending_{};
};

// The table and cache sizes are configurable; the firmware link checks the RAM budget.

} // namespace coretx::crsf::config
