// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/kl16/registers.hpp"

#include <atomic>
#include <cstddef>
#include <optional>
#include <span>
#include <type_traits>

namespace coretx::kl16 {

namespace dma {
inline constexpr std::uintptr_t mux = DMAMUX0_BASE + offsetof(DMAMUX_Type, CHCFG);
inline constexpr std::uintptr_t channels = DMA_BASE + offsetof(DMA_Type, DMA);
using ChannelLayout = std::remove_reference_t<decltype(DMA_Type::DMA[0])>;
inline constexpr auto count_mask = DMA_DSR_BCR_BCR_MASK;
inline constexpr auto done = DMA_DSR_BCR_DONE_MASK;
inline constexpr auto errors = DMA_DSR_BCR_BED_MASK | DMA_DSR_BCR_BES_MASK | DMA_DSR_BCR_CE_MASK;
inline constexpr auto request = DMA_DCR_ERQ_MASK | DMA_DCR_CS_MASK | DMA_DCR_SSIZE(1) |
                                DMA_DCR_DSIZE(1) | DMA_DCR_D_REQ_MASK;
inline constexpr auto irq_on_done = DMA_DCR_EINT_MASK;
inline constexpr auto src_increment = DMA_DCR_SINC_MASK, dst_increment = DMA_DCR_DINC_MASK;
inline constexpr auto irq_mask = (1U << DMA0_IRQn) | (1U << DMA1_IRQn) |
                                 (1U << DMA2_IRQn) | (1U << DMA3_IRQn);

template <typename Io> void clocks() noexcept {
    using namespace registers;
    Io::write32(scgc7, Io::read32(scgc7) | SIM_SCGC7_DMA_MASK);
    Io::write32(scgc6, Io::read32(scgc6) | SIM_SCGC6_DMAMUX_MASK);
}

// Share the setup and teardown code across all four channels to save flash.
template <typename Io>
[[gnu::noinline]] void stop_channel(const unsigned channel) noexcept {
    const auto base = channels + sizeof(ChannelLayout) * channel;
    Io::write8(mux + channel, 0);
    Io::write32(base + offsetof(ChannelLayout, DCR), 0);
    Io::write32(base + offsetof(ChannelLayout, DSR_BCR), done);
    Io::write32(base + offsetof(ChannelLayout, DSR_BCR), 0);
}

template <typename Io>
[[gnu::noinline]] void start_channel(const unsigned channel, const unsigned source,
                                      const std::uintptr_t src, const std::uintptr_t dst,
                                      const std::uint32_t count, const std::uint32_t flags) noexcept {
    stop_channel<Io>(channel);
    const auto base = channels + sizeof(ChannelLayout) * channel;
    Io::write_address(base + offsetof(ChannelLayout, SAR), src);
    Io::write_address(base + offsetof(ChannelLayout, DAR), dst);
    Io::write32(base + offsetof(ChannelLayout, DSR_BCR), count);
    std::atomic_thread_fence(std::memory_order_release);
    Io::write32(base + offsetof(ChannelLayout, DCR), request | flags);
    Io::write8(mux + channel, static_cast<std::uint8_t>(DMAMUX_CHCFG_ENBL_MASK | source));
}

template <typename Io> void stop_all() noexcept {
    clocks<Io>();
    Io::write32(registers::nvic_disable, irq_mask);
    for (unsigned channel{}; channel < sizeof(DMA_Type::DMA) / sizeof(ChannelLayout); ++channel) {
        stop_channel<Io>(channel);
    }
    Io::write32(registers::nvic_clear, irq_mask);
}
} // namespace dma

template <typename Io, unsigned Number, unsigned Source> struct DmaChannel {
    static_assert(Number < sizeof(DMA_Type::DMA) / sizeof(dma::ChannelLayout) &&
                  Source <= DMAMUX_CHCFG_SOURCE_MASK);
    static constexpr auto base = dma::channels + sizeof(dma::ChannelLayout) * Number;
    static constexpr auto status = base + offsetof(dma::ChannelLayout, DSR_BCR);
    static constexpr auto control = base + offsetof(dma::ChannelLayout, DCR);
    static constexpr auto destination = base + offsetof(dma::ChannelLayout, DAR);
    static constexpr auto irq = 1U << (DMA0_IRQn + Number);

    static void stop() noexcept { dma::stop_channel<Io>(Number); }
    static void start(const std::uintptr_t src, const std::uintptr_t dst, const std::uint32_t count,
                      const std::uint32_t flags) noexcept {
        dma::start_channel<Io>(Number, Source, src, dst, count, flags);
    }
    static std::uint32_t state() noexcept { return Io::read32(status); }
};

template <typename Io, typename Channel, std::uintptr_t Data, unsigned Modulo> struct UartDmaRx {
    static_assert(Modulo >= 1 && Modulo <= (DMA_DCR_DMOD_MASK >> DMA_DCR_DMOD_SHIFT));
    static constexpr auto capacity = 8U << Modulo;
    // Reload infrequently without approaching the KL16 byte-count limit.
    static constexpr auto block = 4U * 1024U;
    static_assert(block % capacity == 0);
    static constexpr auto flags = dma::dst_increment | dma::irq_on_done | DMA_DCR_DMOD(Modulo);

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
