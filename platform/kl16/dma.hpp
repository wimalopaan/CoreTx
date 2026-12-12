// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/kl16/registers.hpp"

#include <atomic>
#include <cstddef>
#include <optional>
#include <span>

namespace coretx::kl16 {

namespace dma {
inline constexpr std::uintptr_t mux = 0x40021000;
inline constexpr std::uintptr_t channels = 0x40008100;
inline constexpr auto count_mask = 0xFFFFFFU;
inline constexpr auto done = 1U << 24, errors = 7U << 28;
inline constexpr auto request = (1U << 30) | (1U << 29) | (1U << 20) | (1U << 17) | (1U << 7);
inline constexpr auto irq_on_done = 1U << 31, src_increment = 1U << 22, dst_increment = 1U << 19;

template <typename Io> void clocks() noexcept {
    using namespace registers;
    Io::write32(scgc7, Io::read32(scgc7) | (1U << 8));
    Io::write32(scgc6, Io::read32(scgc6) | (1U << 1));
}

// Share the setup and teardown code across all four channels to save flash.
template <typename Io>
[[gnu::noinline]] void stop_channel(const unsigned channel) noexcept {
    const auto base = channels + 16U * channel;
    Io::write8(mux + channel, 0);
    Io::write32(base + 12U, 0);
    Io::write32(base + 8U, done);
    Io::write32(base + 8U, 0);
}

template <typename Io>
[[gnu::noinline]] void start_channel(const unsigned channel, const unsigned source,
                                      const std::uintptr_t src, const std::uintptr_t dst,
                                      const std::uint32_t count, const std::uint32_t flags) noexcept {
    stop_channel<Io>(channel);
    const auto base = channels + 16U * channel;
    Io::write_address(base, src);
    Io::write_address(base + 4U, dst);
    Io::write32(base + 8U, count);
    std::atomic_thread_fence(std::memory_order_release);
    Io::write32(base + 12U, request | flags);
    Io::write8(mux + channel, static_cast<std::uint8_t>(0x80U | source));
}

template <typename Io> void stop_all() noexcept {
    clocks<Io>();
    Io::write32(registers::nvic_disable, 15);
    for (unsigned channel{}; channel < 4; ++channel) {
        stop_channel<Io>(channel);
    }
    Io::write32(registers::nvic_clear, 15);
}
} // namespace dma

template <typename Io, unsigned Number, unsigned Source> struct DmaChannel {
    static_assert(Number < 4 && Source < 64);
    static constexpr auto base = dma::channels + 16U * Number;
    static constexpr auto status = base + 8U, control = base + 12U;
    static constexpr auto irq = 1U << Number;

    static void stop() noexcept { dma::stop_channel<Io>(Number); }
    static void start(const std::uintptr_t src, const std::uintptr_t dst, const std::uint32_t count,
                      const std::uint32_t flags) noexcept {
        dma::start_channel<Io>(Number, Source, src, dst, count, flags);
    }
    static std::uint32_t state() noexcept { return Io::read32(status); }
};

template <typename Io, typename Channel, std::uintptr_t Data, unsigned Modulo> struct UartDmaRx {
    static_assert(Modulo >= 1 && Modulo <= 15);
    static constexpr auto capacity = 8U << Modulo;
    // Reload infrequently without approaching the KL16 byte-count limit.
    static constexpr auto block = 4U * 1024U;
    static_assert(block % capacity == 0);
    static constexpr auto flags = dma::dst_increment | dma::irq_on_done | (Modulo << 8U);

    static void start() noexcept {
        Io::write32(registers::nvic_disable, Channel::irq);
        received_ = consumed_ = 0;
        Channel::start(Data, reinterpret_cast<std::uintptr_t>(ring_), block, flags);
        Io::write32(registers::nvic_clear, Channel::irq);
        Io::write32(registers::nvic_enable, Channel::irq);
    }
    static void stop() noexcept {
        Io::write32(registers::nvic_disable, Channel::irq);
        Channel::stop();
        Io::write32(registers::nvic_clear, Channel::irq);
    }
    static void interrupt() noexcept {
        const auto status = Channel::state();
        if ((status & dma::errors) != 0) {
            Io::write32(Channel::control, 0);
            Io::write32(registers::nvic_disable, Channel::irq);
        } else if ((status & dma::done) != 0) {
            // The destination is back at the start; only the finite byte counter expired.
            received_ = received_ + block;
            Io::write32(Channel::status, dma::done);
            Io::write32(Channel::status, block);
            Io::write32(Channel::control, dma::request | flags);
        }
    }
    static bool failed() noexcept {
        return (Channel::state() & dma::errors) != 0 || produced() - consumed_ >= capacity;
    }
    static std::optional<std::size_t> read(const std::span<std::uint8_t> bytes) noexcept {
        const auto available = produced() - consumed_;
        if (available >= capacity) {
            return std::nullopt;
        }
        if (available == 0) {
            return 0;
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        std::size_t count{};
        while (count < bytes.size() && count < available) {
            bytes[count] = ring_[(consumed_ + count) & (capacity - 1U)];
            ++count;
        }
        if (failed()) {
            return std::nullopt;
        }
        consumed_ += static_cast<std::uint32_t>(count);
        return count;
    }

  private:
    static std::uint32_t produced() noexcept {
        std::uint32_t received{}, remaining{};
        do {
            received = received_;
            remaining = Channel::state() & dma::count_mask;
        } while (received != received_);
        return received + block - remaining;
    }
    alignas(capacity) inline static volatile std::uint8_t ring_[capacity]{};
    inline static volatile std::uint32_t received_{};
    inline static std::uint32_t consumed_{};
};

} // namespace coretx::kl16
