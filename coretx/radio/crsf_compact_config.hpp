// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/radio/crsf_config.hpp"

#include <cstring>

namespace coretx::crsf::config {

[[nodiscard]] inline std::string_view compact_value(std::array<char, 16>& buffer,
                                                     const Parameter& entry,
                                                     std::int64_t value) noexcept {
    if (entry.numeric()) {
        auto digits = static_cast<std::uint32_t>(value < 0 ? -value : value);
        auto pos = buffer.size();
        unsigned place{};
        do {
            if (entry.decimals != 0 && place == entry.decimals) {
                buffer[--pos] = '.';
            }
            buffer[--pos] = static_cast<char>('0' + digits % 10U);
            digits /= 10U;
            ++place;
        } while (digits != 0 || place <= entry.decimals);
        if (value < 0) {
            buffer[--pos] = '-';
        }
        return {buffer.data() + pos, buffer.size() - pos};
    }
    if (entry.type == CRSF_TEXT_SELECTION) {
        auto text = entry.text;
        auto index = static_cast<std::uint8_t>(value);
        while (index-- != 0) {
            const auto end = text.find(';');
            if (end == std::string_view::npos) {
                return {};
            }
            text.remove_prefix(end + 1U);
        }
        return text.substr(0, text.find(';'));
    }
    return entry.type == CRSF_FOLDER ? ">" : entry.type == CRSF_COMMAND ? "*" : entry.text;
}

class CompactClient {
  public:
    struct Row {
        std::array<char, 16> name;
        std::array<char, 15> value;
        std::uint8_t name_size, value_size, index;
    };

    void open(TimestampUs now) noexcept {
        close();
        mode_ = Mode::devices;
        count_ = 0;
        ping_at_ = now;
        ping_sent_ = false;
    }

    void close() noexcept {
        mode_ = Mode::closed;
        error_ = Error::none;
        command_ = Command::idle;
        task_ = Task::none;
        tx_ = Tx::none;
        waiting_ = false;
        entry_size_ = 0;
    }

    // Telemetry discards the incomplete wire frame. The transaction times out normally;
    // in particular an interrupted reply must never cause a write to be resent.
    void reset_stream() noexcept {}

    [[nodiscard]] Mode mode() const noexcept { return mode_; }
    [[nodiscard]] Error error() const noexcept { return error_; }
    [[nodiscard]] Command command() const noexcept { return command_; }
    [[nodiscard]] bool pending_write() const noexcept { return task_ == Task::value; }
    [[nodiscard]] bool busy() const noexcept { return task_ != Task::none; }
    [[nodiscard]] std::uint8_t device_count() const noexcept { return count_; }
    [[nodiscard]] auto rows() const noexcept { return std::span{rows_}.first(row_count_); }
    [[nodiscard]] std::uint8_t selected_row() const noexcept { return selected_; }
    [[nodiscard]] std::string_view device_name(std::uint8_t index) const noexcept {
        const auto& device = devices_[index];
        return {device.name.data(), device.name_length};
    }
    [[nodiscard]] std::string_view title() const noexcept {
        return folder_ == 0 ? device_name(device_) : std::string_view{title_.data(), title_size_};
    }
    [[nodiscard]] std::optional<Parameter> parameter() const noexcept {
        return entry_size_ == 0 ? std::nullopt
                                : parse(std::span{bytes_}.first(entry_size_), legacy_);
    }

    void select(std::uint8_t index) noexcept {
        if (mode_ != Mode::devices || index >= count_) {
            return;
        }
        device_ = index;
        mode_ = Mode::parameters;
        legacy_ = false;
        folder_parent_ = 0;
        load_folder(0);
    }

    void move(int direction) noexcept {
        if (mode_ == Mode::parameters && !busy() && row_count_ != 0) {
            error_ = Error::none;
            direction_ = direction < 0 ? -1 : 1;
            const int next = selected_ + direction_;
            if (next >= 0 && next < row_count_) {
                selected_ = static_cast<std::uint8_t>(next);
            } else {
                seek(rows_[selected_].index + direction_);
            }
        }
    }

    // True only when the wire buffer contains the selected row.
    [[nodiscard]] bool focus() noexcept {
        if (row_count_ == 0) {
            return false;
        }
        const auto id = child(rows_[selected_].index);
        if (id_ == id && entry_size_ != 0) {
            return true;
        }
        read(Task::reload, id);
        return false;
    }

    void enter(const Parameter& entry) noexcept {
        if (!busy() && entry.type == CRSF_FOLDER) {
            folder_parent_ = folder_;
            load_folder(id_);
        }
    }

    void back(TimestampUs now) noexcept {
        if (mode_ != Mode::parameters || pending_write() || command_ != Command::idle) {
            return;
        }
        if (folder_ == 0) {
            open(now);
        } else {
            load_folder(folder_parent_);
        }
    }

    void refresh() noexcept {
        if (mode_ == Mode::parameters && !busy()) {
            load_folder(folder_);
        }
    }

    [[nodiscard]] bool write(std::int64_t value) noexcept {
        const auto entry = parameter();
        if (busy() || !entry || (!entry->numeric() && entry->type != CRSF_TEXT_SELECTION) ||
            value < entry->minimum || value > entry->maximum) {
            return false;
        }
        const unsigned width = entry->type == CRSF_TEXT_SELECTION ? 1U
                               : entry->type == CRSF_FLOAT        ? 4U
                                                                  : 1U << (entry->type / 2U);
        const auto raw = static_cast<std::uint32_t>(value);
        for (unsigned i = 0; i < width; ++i) {
            write_[i] = static_cast<std::uint8_t>(raw >> ((width - i - 1U) * 8U));
        }
        write_size_ = static_cast<std::uint8_t>(width);
        value_ = raw;
        write_type_ = entry->type;
        schedule(Task::value, Tx::write);
        return true;
    }

    void start_command(TimestampUs now) noexcept {
        const auto entry = parameter();
        if (busy() || !entry || entry->type != CRSF_COMMAND) {
            return;
        }
        command_started_ = now;
        if (entry->value == 0) {
            command_write(1, Command::starting);
        } else if (entry->value == 2 || entry->value == 3) {
            task_ = Task::command;
            command_status(*entry, now);
        } else {
            error_ = Error::verification;
        }
    }

    void confirm_command() noexcept {
        if (command_ == Command::confirmation && tx_ == Tx::none) {
            command_write(4, Command::starting);
        }
    }

    void cancel_command() noexcept {
        if (command_ == Command::confirmation || command_ == Command::running) {
            command_write(5, Command::cancelling);
        }
    }

    void service(TimestampUs now) noexcept {
        if (mode_ == Mode::devices && ping_sent_ && now - ping_at_ >= 1'000'000_us) {
            ping_sent_ = false;
        }
        if (waiting_ && now - requested_at_ >= timeout()) {
            waiting_ = false;
            if (tx_ == Tx::write) {
                tx_ = Tx::read; // Verify without repeating a value write or a command action.
            } else if (++retries_ >= (address() == CRSF_ADDRESS_CRSF_TRANSMITTER ? 3 : 5)) {
                failed(Error::timeout);
            }
        }
        if (task_ == Task::command) {
            if (now - command_started_ >= 60'000'000_us) {
                failed(Error::timeout);
            } else if (tx_ == Tx::none &&
                       (command_ == Command::running || command_ == Command::cancelling) &&
                       now - command_at_ >= poll_interval_) {
                command_write(6, command_);
            }
        }
    }

    [[nodiscard]] std::size_t next_frame_size() const noexcept {
        if (mode_ == Mode::devices) {
            return ping_sent_ ? 0 : 6;
        }
        if (mode_ != Mode::parameters || waiting_) {
            return 0;
        }
        return tx_ == Tx::write ? write_size_ + 7U : tx_ == Tx::read ? 8U : 0U;
    }

    [[nodiscard]] std::size_t next_frame(TimestampUs now, Frame& frame) noexcept {
        service(now);
        const auto size = next_frame_size();
        if (size == 0) {
            return 0;
        }
        frame[0] = CRSF_ADDRESS_CRSF_TRANSMITTER;
        frame[1] = static_cast<std::uint8_t>(size - 2);
        frame[4] = CRSF_ADDRESS_RADIO_TRANSMITTER;
        if (mode_ == Mode::devices) {
            frame[2] = CRSF_FRAMETYPE_DEVICE_PING;
            frame[3] = CRSF_ADDRESS_BROADCAST;
            ping_sent_ = true;
            ping_at_ = now;
        } else {
            frame[3] = address();
            frame[5] = id_;
            if (tx_ == Tx::write) {
                frame[2] = CRSF_FRAMETYPE_PARAMETER_WRITE;
                std::copy_n(write_.begin(), write_size_, frame.begin() + 6);
            } else {
                frame[2] = CRSF_FRAMETYPE_PARAMETER_READ;
                frame[6] = chunk_;
            }
            waiting_ = true;
            requested_at_ = now;
        }
        frame[size - 1] = crc8(std::span{frame}.subspan(2, size - 3));
        return size;
    }

    // Only call immediately after preparing a frame that was definitely not transmitted.
    void defer_frame() noexcept {
        waiting_ = false;
        if (mode_ == Mode::devices) {
            ping_sent_ = false;
        }
    }

    // Telemetry supplies a complete CRC-checked extended frame.
    void on_frame(std::span<const std::uint8_t> frame, TimestampUs now) noexcept {
        if (mode_ == Mode::closed || frame.size() < 6 ||
            (frame[3] != CRSF_ADDRESS_RADIO_TRANSMITTER && frame[3] != CRSF_ADDRESS_BROADCAST)) {
            return;
        }
        const auto data = frame.subspan(5, frame.size() - 6);
        if (mode_ == Mode::devices) {
            if (frame[2] == CRSF_FRAMETYPE_DEVICE_INFO) {
                observe_device(frame[4], data);
            }
            return;
        }
        if (frame[4] != address() || data.empty() || data[0] != id_) {
            return;
        }
        if (frame[2] == CRSF_FRAMETYPE_PARAMETER_WRITE && task_ == Task::value && waiting_ &&
            tx_ == Tx::write) {
            if (data.size() != write_size_ + 1U ||
                !std::equal(data.begin() + 1, data.end(), write_.begin())) {
                failed(Error::verification);
            } else {
                waiting_ = false;
                tx_ = Tx::read;
            }
            return;
        }
        if (frame[2] != CRSF_FRAMETYPE_PARAMETER_SETTINGS_ENTRY || data.size() < 2 ||
            (!waiting_ && !(task_ == Task::command && tx_ == Tx::none)) ||
            (chunk_ != 0 && data[1] != remaining_)) {
            return;
        }
        const auto payload = data.subspan(2);
        if (payload.size() > bytes_.size() - size_ || (chunk_ == 255 && data[1] != 0)) {
            failed(Error::capacity);
            return;
        }
        entry_size_ = 0;
        std::copy(payload.begin(), payload.end(), bytes_.begin() + size_);
        size_ = static_cast<std::uint16_t>(size_ + payload.size());
        waiting_ = false;
        retries_ = 0;
        if (data[1] != 0) {
            ++chunk_;
            remaining_ = static_cast<std::uint8_t>(data[1] - 1U);
            tx_ = Tx::read;
            return;
        }
        complete(now);
    }

  private:
    enum class Task : std::uint8_t { none, folder, browse, reload, value, command };
    enum class Tx : std::uint8_t { none, read, write };
    struct DiscoveredDevice {
        std::array<char, 20> name{};
        std::uint8_t address{};
        std::uint8_t parameters{};
        std::uint8_t name_length{};
    };

    [[nodiscard]] std::uint8_t address() const noexcept { return devices_[device_].address; }
    [[nodiscard]] DurationUs timeout() const noexcept {
        return address() == CRSF_ADDRESS_CRSF_TRANSMITTER ? 500'000_us : 1'000'000_us;
    }
    void observe_device(std::uint8_t address, std::span<const std::uint8_t> data) noexcept {
        detail::Reader reader{data};
        const auto name = reader.text();
        if (!reader.valid() ||
            data.size() - reader.position() < DEVICE_INFORMATION_FIXED_PAYLOAD_LENGTH ||
            address == CRSF_ADDRESS_BROADCAST || address == CRSF_ADDRESS_RADIO_TRANSMITTER) {
            return;
        }
        std::uint8_t index{};
        while (index < count_ && devices_[index].address != address) {
            ++index;
        }
        if (index == devices_.size()) {
            error_ = Error::capacity;
            return;
        }
        if (index == count_) {
            ++count_;
        }
        auto& device = devices_[index];
        device.address = address;
        device.parameters = data[reader.position() + 12];
        device.name_length = static_cast<std::uint8_t>(std::min(name.size(), device.name.size()));
        std::copy_n(name.begin(), device.name_length, device.name.begin());
    }
    [[gnu::noinline]] void schedule(Task task, Tx tx) noexcept {
        task_ = task;
        tx_ = tx;
        error_ = Error::none;
        waiting_ = false;
        retries_ = chunk_ = 0;
        size_ = 0;
    }
    void read(Task task, std::uint8_t id) noexcept {
        entry_size_ = 0;
        id_ = id;
        schedule(task, Tx::read);
    }
    void load_folder(std::uint8_t id) noexcept {
        folder_ = id;
        title_size_ = child_count_ = row_count_ = selected_ = 0;
        entry_size_ = 0;
        limit_ = 0;
        if (legacy_ && id == 0) {
            list_folder();
        } else {
            read(Task::folder, id);
        }
    }
    void list_folder() noexcept {
        limit_ = legacy_ ? devices_[device_].parameters
                         : child_count_ + (devices_[device_].parameters == 255 && folder_ != 255);
        task_ = Task::none;
        tx_ = Tx::none;
        waiting_ = false;
        direction_ = 1;
        filling_ = true;
        seek(0);
    }
    [[nodiscard]] std::uint8_t child(int index) const noexcept {
        return legacy_                ? static_cast<std::uint8_t>(index + 1)
               : index < child_count_ ? children_[static_cast<std::size_t>(index)]
                                      : std::uint8_t{255};
    }
    void seek(int index) noexcept {
        if (index >= 0 && index < limit_) {
            candidate_ = static_cast<std::int16_t>(index);
            read(Task::browse, child(index));
        } else {
            filling_ = false;
            task_ = Task::none;
            tx_ = Tx::none;
        }
    }
    void summarize(Row& row, const Parameter& entry) noexcept {
        std::array<char, 16> buffer{};
        const auto value = compact_value(buffer, entry, entry.value);
        row.name_size = static_cast<std::uint8_t>(std::min(entry.name.size(), row.name.size()));
        row.value_size = static_cast<std::uint8_t>(std::min(value.size(), row.value.size()));
        if (row.name_size != 0) {
            std::memcpy(row.name.data(), entry.name.data(), row.name_size);
        }
        if (row.value_size != 0) {
            std::memcpy(row.value.data(), value.data(), row.value_size);
        }
    }
    void append_row(const Parameter& entry) noexcept {
        if (filling_) {
            auto& row = rows_[row_count_++];
            row.index = static_cast<std::uint8_t>(candidate_);
            summarize(row, entry);
            filling_ = row_count_ < rows_.size();
        } else {
            if (direction_ > 0) {
                std::memmove(rows_.data(), rows_.data() + 1, (row_count_ - 1U) * sizeof(Row));
                selected_ = static_cast<std::uint8_t>(row_count_ - 1);
            } else {
                std::memmove(rows_.data() + 1, rows_.data(), (row_count_ - 1U) * sizeof(Row));
                selected_ = 0;
            }
            auto& row = rows_[selected_];
            row.index = static_cast<std::uint8_t>(candidate_);
            summarize(row, entry);
        }
    }
    [[nodiscard]] std::uint8_t parent(const Parameter& entry) const noexcept {
        // Legacy devices use both 0 and 255 to denote root. A modern folder can have ID 255.
        return legacy_ && entry.parent == 255 && folder_ != 255 ? 0 : entry.parent;
    }
    void complete(TimestampUs now) noexcept {
        const auto task = task_;
        tx_ = Tx::none;
        const auto bytes = std::span{bytes_}.first(size_);
        const bool out_of_range =
            bytes.size() >= 2 && (bytes[1] & CRSF_FIELD_TYPE_MASK) == CRSF_OUT_OF_RANGE;
        if (out_of_range) {
            failed(Error::unsupported);
            return;
        }
        const auto entry = parse(bytes, legacy_);
        if (!entry) {
            failed(Error::malformed);
            return;
        }
        if (task == Task::folder) {
            if (entry->type != CRSF_FOLDER || (folder_ != 0 && entry->parent == folder_)) {
                failed(Error::malformed);
                return;
            }
            if (folder_ != 0) {
                folder_parent_ = legacy_ && entry->parent == 255 ? 0 : entry->parent;
                title_size_ =
                    static_cast<std::uint8_t>(std::min(entry->name.size(), title_.size()));
                std::copy_n(entry->name.begin(), title_size_, title_.begin());
            }
            if (!legacy_) {
                std::array<std::uint8_t, 32> seen{};
                for (const auto id : entry->children) {
                    const auto mask = static_cast<std::uint8_t>(1U << (id % 8U));
                    if (id == 0 || id == folder_ || (seen[id / 8U] & mask) != 0) {
                        failed(Error::malformed);
                        return;
                    }
                    seen[id / 8U] |= mask;
                    children_[child_count_++] = id;
                }
            }
            list_folder();
            return;
        }
        if (task == Task::browse || task == Task::reload) {
            if (id_ == folder_ || parent(*entry) != folder_ || entry->hidden) {
                if (task == Task::browse) {
                    seek(candidate_ + direction_);
                } else {
                    failed(Error::malformed);
                }
                return;
            }
            if (task == Task::browse) {
                append_row(*entry);
                if (filling_ && candidate_ + 1 < limit_) {
                    seek(candidate_ + 1);
                    return;
                }
                filling_ = false;
            } else {
                summarize(rows_[selected_], *entry);
            }
        }
        entry_size_ = size_;
        chunk_ = 0;
        size_ = 0;
        if (task == Task::command) {
            command_status(*entry, now);
            return;
        }
        task_ = Task::none;
        if (task == Task::value) {
            summarize(rows_[selected_], *entry);
            const bool match =
                entry->type == write_type_ && static_cast<std::uint32_t>(entry->value) == value_;
            error_ = match ? Error::none : Error::verification;
        }
    }
    void failed(Error error) noexcept {
        waiting_ = false;
        if (task_ == Task::folder && folder_ == 0 && !legacy_ &&
            (error == Error::timeout || error == Error::unsupported)) {
            legacy_ = true;
            list_folder();
            return;
        }
        if (task_ == Task::browse) {
            seek(candidate_ + direction_);
            if (error != Error::unsupported) {
                error_ = error;
            }
            return;
        }
        filling_ = false;
        task_ = Task::none;
        tx_ = Tx::none;
        command_ = Command::idle;
        error_ = error;
    }
    void command_write(std::uint8_t value, Command state) noexcept {
        command_ = state;
        write_[0] = value;
        write_size_ = 1;
        schedule(Task::command, Tx::write);
    }
    void command_status(const Parameter& entry, TimestampUs now) noexcept {
        if (entry.type != CRSF_COMMAND ||
            (entry.value != 0 && entry.value != 2 && entry.value != 3)) {
            failed(Error::verification);
            return;
        }
        if (entry.value == 0) {
            command_ = Command::idle;
            task_ = Task::none;
        } else if (command_ != Command::cancelling) {
            command_ = entry.value == 3 ? Command::confirmation : Command::running;
        }
        command_at_ = now;
        poll_interval_ =
            entry.timeout == 0 ? 250'000_us : DurationUs{std::uint32_t{entry.timeout} * 100'000U};
    }

    // ID 255 cannot appear in a modern list (it is the terminator), so probe it separately.
    std::array<std::uint8_t, 254> children_{};
    std::array<std::uint8_t, 320> bytes_{};
    std::array<std::uint8_t, 4> write_{};
    std::array<DiscoveredDevice, 4> devices_{};
    std::array<char, 20> title_{};
    std::array<Row, 4> rows_{};
    std::uint32_t value_{};
    TimestampUs requested_at_{};
    TimestampUs ping_at_{};
    TimestampUs command_started_{};
    TimestampUs command_at_{};
    DurationUs poll_interval_{};
    std::uint16_t size_{};
    std::uint16_t entry_size_{};
    std::int16_t candidate_{};
    std::int16_t limit_{};
    std::int8_t direction_{};
    std::uint8_t count_{};
    std::uint8_t device_{};
    std::uint8_t folder_{};
    std::uint8_t folder_parent_{};
    std::uint8_t title_size_{};
    std::uint8_t child_count_{};
    std::uint8_t row_count_{};
    std::uint8_t selected_{};
    std::uint8_t id_{};
    std::uint8_t write_size_{};
    std::uint8_t write_type_{};
    std::uint8_t chunk_{};
    std::uint8_t remaining_{};
    std::uint8_t retries_{};
    Mode mode_{};
    Error error_{};
    Command command_{};
    Task task_{};
    Tx tx_{};
    bool waiting_{};
    bool legacy_{};
    bool ping_sent_{};
    bool filling_{};
};

} // namespace coretx::crsf::config
