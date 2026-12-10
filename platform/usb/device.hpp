// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

namespace coretx::firmware::usb {
[[nodiscard]] bool initialize() noexcept;
void service() noexcept;
[[nodiscard]] bool connected() noexcept;
[[nodiscard]] std::size_t read(std::uint8_t* bytes, std::size_t size) noexcept;
[[nodiscard]] std::size_t write(const std::uint8_t* bytes, std::size_t size) noexcept;
struct Link {
    [[nodiscard]] static bool initialize() noexcept { return usb::initialize(); }
    static void service() noexcept { usb::service(); }
    [[nodiscard]] static bool connected() noexcept { return usb::connected(); }
    [[nodiscard]] static std::size_t read(std::uint8_t* bytes, std::size_t size) noexcept {
        return usb::read(bytes, size);
    }
    [[nodiscard]] static std::size_t write(const std::uint8_t* bytes, std::size_t size) noexcept {
        return usb::write(bytes, size);
    }
};
} // namespace coretx::firmware::usb
