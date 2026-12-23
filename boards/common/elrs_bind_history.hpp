// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/calibration_storage.hpp"
#include "boards/common/sd_storage.hpp"

#include <string_view>
#include <type_traits>

namespace coretx::firmware {

template <typename Memory> class ElrsBindHistory {
    inline static constexpr bool on_sd = std::is_same_v<Memory, SdStorage>;
    using Medium = std::conditional_t<on_sd, SdBindHistoryFile, Memory>;
    using Transfer = SlotTransfer<Medium>;

  public:
    inline static constexpr std::uint8_t capacity =
        on_sd || features::x9e || features::pocket || features::t12 ? 5 : 3;
    inline static constexpr std::size_t max_length = 52;

    [[nodiscard]] constexpr bool owns_memory() const noexcept { return transfer_.active(); }
    [[nodiscard]] constexpr bool busy() const noexcept {
        return owns_memory() || command_ != Command::none;
    }
    [[nodiscard]] constexpr bool error() const noexcept { return error_; }
    [[nodiscard]] constexpr std::uint8_t count() const noexcept {
        return initialized_ ? order_.count : 0;
    }

    // A cache miss schedules a read without retaining the caller's buffer. Retry when idle
    // with room for the text and terminating NUL.
    [[nodiscard]] constexpr bool read(const std::uint8_t index, std::span<char> buffer) noexcept {
        if (busy() || index >= count() || buffer.empty()) {
            return false;
        }
        if (cache_ == order_.slots[index]) {
            if (buffer.size() <= record_[0]) {
                return false;
            }
            for (std::size_t i = 0; i < record_[0]; ++i) {
                buffer[i] = static_cast<char>(record_[i + 1]);
            }
            buffer[record_[0]] = '\0';
            return true;
        }
        cursor_ = index;
        (void)request(Command::read);
        return false;
    }

    [[nodiscard]] constexpr bool add(const std::string_view text) noexcept {
        return put(no_slot, text);
    }

    [[nodiscard]] constexpr bool replace(const std::uint8_t index,
                                         const std::string_view text) noexcept {
        return index < count() && put(index, text);
    }

    [[nodiscard]] constexpr bool remove(const std::uint8_t index) noexcept {
        if (index >= count() || !request(Command::remove)) {
            return false;
        }
        cursor_ = index;
        return true;
    }

    [[nodiscard]] constexpr bool clear() noexcept { return request(Command::clear); }

    constexpr void service(const TimestampUs now, const StorageProbeResult probe) noexcept {
        if (!transfer_.active()) {
            if (Medium::busy()) {
                return;
            }
            if (!initialized_) {
                const auto selection = select_memory<Medium>(probe);
                if (selection == ProbeSelection::wait) {
                    return;
                }
                bank_ = no_slot;
                order_ = {};
                generation_ = 0;
                cache_ = no_slot;
                if (selection != ProbeSelection::selected) {
                    initialized_ = unavailable_ = true;
                    finish(true);
                    return;
                }
                stage_ = Stage::first;
                transfer_.read(address(0), metadata());
            } else if (!start_command()) {
                return;
            }
        }

        switch (transfer_.service(now)) {
        case Transfer::Result::busy:
            return;
        case Transfer::Result::failed:
        case Transfer::Result::mismatch:
            if (stage_ == Stage::first || stage_ == Stage::second) {
                initialized_ = unavailable_ = true;
                order_ = {};
            } else if (stage_ == Stage::commit) {
                // The commit may have reached the medium despite an I/O or verify failure.
                initialized_ = false;
            }
            finish(true);
            return;
        case Transfer::Result::done:
            complete();
            return;
        }
    }

  private:
    inline static constexpr std::uint8_t no_slot = 0xFF;
    inline static constexpr std::uint8_t magic = 0xB1;
    inline static constexpr std::size_t checksum_size = 4;
    inline static constexpr std::size_t metadata_size = 6 + capacity + checksum_size;
    inline static constexpr std::size_t pages = 2 + capacity + 1;
    // Two directory banks plus one spare entry allow a commit without rewriting live entries.
    // The entire range is below calibration and the model reset range on physical EEPROMs.
    inline static constexpr std::size_t base =
        on_sd ? 0 : calibration_storage::base_address - pages * Medium::page_size;
    static_assert(metadata_size <= Medium::page_size);
    static_assert(1 + max_length + checksum_size <= Medium::page_size);
    static_assert(base % Medium::page_size == 0);
    static_assert([] {
        if constexpr (requires { Medium::capacity; }) {
            return base + pages * Medium::page_size <= Medium::capacity;
        }
        return true;
    }());

    enum class Command : std::uint8_t { none, read, add, remove, clear };
    enum class Stage : std::uint8_t { first, second, read, compare, entry, commit };

    struct Order {
        std::array<std::uint8_t, capacity> slots{};
        std::uint8_t count{};

        constexpr void remove(const std::uint8_t index) noexcept {
            for (auto i = index; i + 1 < count; ++i) {
                slots[i] = slots[i + 1];
            }
            --count;
        }
        constexpr void prepend(const std::uint8_t slot) noexcept {
            count = std::min<std::uint8_t>(capacity, static_cast<std::uint8_t>(count + 1));
            for (std::size_t i = count; i > 1; --i) {
                slots[i - 1] = slots[i - 2];
            }
            slots[0] = slot;
        }
        [[nodiscard]] constexpr std::uint8_t free_slot() const noexcept {
            const auto live = std::span{slots}.first(count);
            std::uint8_t slot = 0;
            while (std::ranges::find(live, slot) != live.end()) {
                ++slot;
            }
            return slot;
        }
    };

    [[nodiscard]] static constexpr std::uint16_t address(const std::uint8_t page) noexcept {
        return static_cast<std::uint16_t>(base + page * Medium::page_size);
    }
    [[nodiscard]] constexpr std::span<std::uint8_t> metadata() noexcept {
        return std::span{record_}.first(metadata_size);
    }
    [[nodiscard]] static constexpr std::uint32_t
    word(const std::span<const std::uint8_t> bytes) noexcept {
        return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
               (static_cast<std::uint32_t>(bytes[2]) << 16) |
               (static_cast<std::uint32_t>(bytes[3]) << 24);
    }
    static constexpr void put_word(const std::span<std::uint8_t> bytes,
                                   std::uint32_t value) noexcept {
        for (std::size_t i = 0; i < checksum_size; ++i) {
            bytes[i] = static_cast<std::uint8_t>(value);
            value >>= 8;
        }
    }
    static constexpr void seal(const std::span<std::uint8_t> bytes) noexcept {
        put_word(bytes.last(checksum_size),
                 storage::crc32(bytes.first(bytes.size() - checksum_size)));
    }
    [[nodiscard]] static constexpr bool sealed(const std::span<const std::uint8_t> bytes) noexcept {
        return word(bytes.last(checksum_size)) ==
               storage::crc32(bytes.first(bytes.size() - checksum_size));
    }

    constexpr void load_order(const std::uint8_t bank) noexcept {
        if (record_[0] != magic || record_[5] > capacity || !sealed(metadata())) {
            return;
        }
        const auto candidate_generation = word(std::span{record_}.subspan(1, 4));
        const auto difference = candidate_generation - generation_;
        if (bank_ != no_slot && (difference == 0 || difference >= 0x80000000U)) {
            return;
        }
        std::uint8_t seen{};
        for (std::uint8_t i = 0; i < record_[5]; ++i) {
            const auto slot = record_[6 + i];
            if (slot > capacity || (seen & (1U << slot)) != 0) {
                return;
            }
            seen |= static_cast<std::uint8_t>(1U << slot);
        }
        order_.count = record_[5];
        std::copy_n(record_.begin() + 6, order_.count, order_.slots.begin());
        bank_ = bank;
        generation_ = candidate_generation;
    }

    [[nodiscard]] constexpr bool request(const Command command) noexcept {
        if (busy() || unavailable_) {
            return false;
        }
        error_ = false;
        command_ = command;
        return true;
    }
    [[nodiscard]] constexpr bool put(const std::uint8_t replaced,
                                     const std::string_view text) noexcept {
        if (text.empty() || text.size() > max_length || text.find('\0') != std::string_view::npos ||
            !request(Command::add)) {
            return false;
        }
        replaced_ = replaced;
        std::copy(text.begin(), text.end(), input_.begin());
        length_ = static_cast<std::uint8_t>(text.size());
        return true;
    }
    constexpr void finish(const bool failed = false) noexcept {
        error_ = failed;
        command_ = Command::none;
    }
    constexpr void start_read(const Stage stage) noexcept {
        stage_ = stage;
        cache_ = no_slot;
        transfer_.read(address(static_cast<std::uint8_t>(2 + order_.slots[cursor_])), record_);
    }
    [[nodiscard]] constexpr bool start_command() noexcept {
        switch (command_) {
        case Command::none:
            return false;
        case Command::read:
            start_read(Stage::read);
            break;
        case Command::add:
            pending_ = order_;
            if (replaced_ != no_slot) pending_.remove(replaced_);
            cursor_ = 0;
            if (count() != 0) {
                start_read(Stage::compare);
            } else {
                start_entry();
            }
            break;
        case Command::remove:
            pending_ = order_;
            pending_.remove(cursor_);
            commit_order();
            break;
        case Command::clear:
            if (count() == 0) {
                finish();
                return false;
            }
            pending_ = {};
            commit_order();
            break;
        }
        return true;
    }
    constexpr void start_entry() noexcept {
        stage_ = Stage::entry;
        cache_ = no_slot;
        const auto slot = order_.free_slot();
        pending_.prepend(slot);
        record_.fill(0);
        record_[0] = length_;
        std::copy_n(input_.begin(), length_, record_.begin() + 1);
        seal(record_);
        // No live directory references the spare slot until its write is verified.
        transfer_.write(address(static_cast<std::uint8_t>(2 + slot)), record_, record_.size(),
                        false);
    }
    constexpr void commit_order() noexcept {
        stage_ = Stage::commit;
        cache_ = no_slot;
        auto bytes = metadata();
        std::ranges::fill(bytes, 0);
        bytes[0] = magic;
        put_word(bytes.subspan(1, 4), generation_ + 1);
        bytes[5] = pending_.count;
        std::copy_n(pending_.slots.begin(), pending_.count, bytes.begin() + 6);
        seal(bytes);
        transfer_.write(address(next_bank()), bytes, bytes.size(), false);
    }
    [[nodiscard]] constexpr std::uint8_t next_bank() const noexcept { return bank_ == 0 ? 1 : 0; }
    [[nodiscard]] constexpr bool valid_entry() const noexcept {
        return record_[0] != 0 && record_[0] <= max_length && sealed(record_);
    }

    constexpr void complete() noexcept {
        switch (stage_) {
        case Stage::first:
            load_order(0);
            stage_ = Stage::second;
            transfer_.read(address(1), metadata());
            break;
        case Stage::second:
            load_order(1);
            initialized_ = true;
            break;
        case Stage::read:
            if (valid_entry()) {
                cache_ = order_.slots[cursor_];
            }
            finish(cache_ == no_slot);
            break;
        case Stage::compare:
            if (valid_entry() && record_[0] == length_ &&
                std::equal(input_.begin(), input_.begin() + length_, record_.begin() + 1,
                           [](const char a, const std::uint8_t b) {
                               return static_cast<std::uint8_t>(a) == b;
                           })) {
                if (cursor_ == 0 && (replaced_ == no_slot || replaced_ == 0)) {
                    cache_ = order_.slots[0];
                    finish();
                    break;
                }
                if (cursor_ != replaced_) {
                    pending_.remove(static_cast<std::uint8_t>(cursor_ - (replaced_ < cursor_)));
                }
                pending_.prepend(order_.slots[cursor_]);
                commit_order();
            } else if (++cursor_ < count()) {
                start_read(Stage::compare);
            } else {
                start_entry();
            }
            break;
        case Stage::entry:
            commit_order();
            break;
        case Stage::commit:
            bank_ = next_bank();
            ++generation_;
            order_ = pending_;
            finish();
            break;
        }
    }

    Transfer transfer_{};
    std::array<std::uint8_t, 1 + max_length + checksum_size> record_{};
    std::array<char, max_length> input_{};
    Order order_{}, pending_{};
    std::uint32_t generation_{};
    std::uint8_t bank_{no_slot}, cache_{no_slot}, cursor_{}, length_{};
    std::uint8_t replaced_{no_slot};
    Command command_{};
    Stage stage_{};
    bool initialized_{}, unavailable_{}, error_{};
};

} // namespace coretx::firmware
