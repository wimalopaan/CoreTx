// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace coretx {

template <std::size_t Count> class FixedBitset {
    static_assert((Count > 0) && (Count <= 64), "FixedBitset requires 1 to 64 bits");
    using Bits = std::conditional_t<(Count <= 32), std::uint32_t, std::uint64_t>;

  public:
    [[nodiscard]] static constexpr std::size_t size() noexcept { return Count; }

    [[nodiscard]] constexpr bool test(const std::size_t index) const noexcept {
        return (bits_ & mask(index)) != 0;
    }

    [[nodiscard]] constexpr bool operator[](const std::size_t index) const noexcept {
        return test(index);
    }

    constexpr void set(const std::size_t index) noexcept { bits_ |= mask(index); }
    constexpr void reset(const std::size_t index) noexcept { bits_ &= ~mask(index); }
    constexpr void clear() noexcept { bits_ = 0; }

  private:
    // Indexed operations require index < Count, as with FixedVector.
    [[nodiscard]] static constexpr Bits mask(const std::size_t index) noexcept {
#if defined(__STDC_HOSTED__) && !__STDC_HOSTED__ && (defined(__GNUC__) || defined(__clang__))
        if (index >= Count) {
            __builtin_trap();
        }
#else
        assert(index < Count);
#endif
        return Bits{1} << index;
    }

    Bits bits_{};
};

} // namespace coretx
