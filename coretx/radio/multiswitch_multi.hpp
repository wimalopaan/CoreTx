// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/radio/multiswitch.hpp"

namespace coretx::multiswitch {

namespace detail {
inline constexpr Model empty_multilink_model{};
}

// Each link owns its own scheduler and retirement state. Do not call sent()
// unless that link actually started transmitting the frame returned by frame().
template <std::size_t N> class MultiLinkPages {
  public:
    static_assert(N > 0, "at least one link is required");
    using SetResult = Pages::SetResult;
    static constexpr std::size_t link_count = N;

    // Drivers may use each link's scheduler directly. Mutate page state only
    // through MultiLinkPages so that all schedulers see the same inputs.
    [[nodiscard]] constexpr Pages* link(const std::size_t index) noexcept {
        return index < link_count ? &links_[index] : nullptr;
    }
    [[nodiscard]] constexpr const Pages* link(const std::size_t index) const noexcept {
        return index < link_count ? &links_[index] : nullptr;
    }

    [[nodiscard]] constexpr SetResult set_manual(const std::size_t page, const std::size_t button,
                                                 const bool on) noexcept {
        const auto result = links_[0].set_manual(page, button, on);
        for (std::size_t i{1}; i < link_count; ++i) {
            (void)links_[i].set_manual(page, button, on);
        }
        return result;
    }

    constexpr std::uint32_t configure(const Model& model) noexcept {
        const auto invalidated = links_[0].configure(model);
        for (std::size_t i{1}; i < link_count; ++i) {
            (void)links_[i].configure(model);
        }
        return invalidated;
    }

    // Keep each link's retiring addresses while releasing all old model inputs.
    // The new model must outlive subsequent calls, as for configure().
    constexpr std::uint32_t reset_model(const Model& model) noexcept {
        const auto invalidated = configure(detail::empty_multilink_model);
        (void)configure(model);
        return invalidated;
    }

    constexpr bool
    update(const std::optional<std::size_t> active, const std::optional<std::size_t> held,
           const std::optional<std::size_t> tapped, const Controls* const controls = nullptr,
           const LogicalFrame& logical = {}, const std::uint32_t remote_held = 0) noexcept {
        const auto changed = links_[0].update(active, held, tapped, controls, logical, remote_held);
        for (std::size_t i{1}; i < link_count; ++i) {
            (void)links_[i].update(active, held, tapped, controls, logical, remote_held);
        }
        return changed;
    }

    [[nodiscard]] constexpr std::optional<std::size_t> due(const std::size_t link,
                                                           const TimestampUs now) const noexcept {
        return link < link_count ? links_[link].due(now) : std::nullopt;
    }

    [[nodiscard]] constexpr Frame frame(const std::size_t link,
                                        const std::size_t index) const noexcept {
        return link < link_count && index < maximum_addresses ? links_[link].frame(index) : Frame{};
    }

    constexpr void sent(const std::size_t link, const std::size_t index,
                        const TimestampUs now) noexcept {
        if (link < link_count && index < maximum_addresses) {
            links_[link].sent(index, now);
        }
    }

    [[nodiscard]] constexpr std::uint8_t switches(const std::size_t index) const noexcept {
        return index < multiswitch_page_count ? links_[0].switches(index) : 0;
    }
    [[nodiscard]] constexpr std::uint32_t states() const noexcept { return links_[0].states(); }
    [[nodiscard]] constexpr std::uint32_t available() const noexcept {
        return links_[0].available();
    }

  private:
    std::array<Pages, link_count> links_{};
};

} // namespace coretx::multiswitch
