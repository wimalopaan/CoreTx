// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/core/core.hpp"

namespace coretx::firmware {

inline constexpr std::size_t switch_label_rows = 7;
inline constexpr std::size_t switch_labels_per_page = switch_label_rows * (features::x9e ? 2 : 1);

[[nodiscard]] constexpr std::string_view switch_label_text(const MultiSwitchLabel& label) noexcept {
    const std::string_view text{label.data(), label.size()};
    const auto first = text.find_first_not_of(std::string_view{" \0", 2});
    if (first == text.npos) return {};
    return text.substr(first, text.find_last_not_of(std::string_view{" \0", 2}) - first + 1);
}

class SwitchLabelUsage {
    using Positions = std::uint16_t;
    enum class KernelUse : std::uint8_t { input, channel, logical, arming };

  public:
    using Suffix = std::array<char, 6>;

    template <typename ModelType, typename Diagnostics>
    constexpr SwitchLabelUsage(const ModelType& model, const Diagnostics& diagnostics) noexcept
        : analogs_{diagnostics.analog_mask()}, switches_{diagnostics.switch_mask()} {
        const auto conditions = condition_switch_mask(analogs_, switches_);
        const auto six = diagnostics.six_mask();
        for (std::size_t i{}; i < physical_switch_count; ++i) {
            if (!(conditions & (1U << i))) continue;
            if (six & (1U << i)) {
                constexpr auto all = (1U << SwitchLabels::positions) - 1U;
                available_[i] = static_cast<Positions>(all & ~(bit(SwitchPosition::pos1) - 1U));
            } else {
                available_[i] = bit(SwitchPosition::up) | bit(SwitchPosition::down);
                if (diagnostics.three_position(i)) available_[i] |= bit(SwitchPosition::middle);
            }
        }
        visit_kernel(model, [&](const auto, const auto, const auto input, const auto positions) {
            used_[input] |= positions;
        });
        visit_multiswitch(model, [&](const std::size_t, const std::size_t,
                                     const Condition value, const std::string_view) {
            locked_[value.index()] |= matching(value);
        });
    }

    [[nodiscard]] constexpr bool editable(const std::size_t key) const noexcept {
        const auto input = key / SwitchLabels::positions;
        const auto mask = 1U << (key % SwitchLabels::positions);
        return input < physical_switch_count && (used_[input] & mask) && !(locked_[input] & mask);
    }

    template <typename Visitor>
    constexpr void visit(Visitor visitor) const noexcept {
        std::size_t row{};
        for (std::size_t input{}; input < physical_switch_count; ++input) {
            auto positions = static_cast<unsigned>(used_[input] | locked_[input]);
            while (positions) {
                const auto code = std::countr_zero(positions);
                const auto position = static_cast<SwitchPosition>(code - 1);
                visitor(row++, input, position, (locked_[input] & (1U << code)) != 0);
                positions &= positions - 1;
            }
        }
    }

    [[nodiscard]] constexpr std::size_t size() const noexcept {
        std::size_t count{};
        for (std::size_t i{}; i < physical_switch_count; ++i) {
            count += static_cast<std::size_t>(std::popcount(static_cast<unsigned>(used_[i] | locked_[i])));
        }
        return count;
    }

    template <typename ModelType, typename Visitor>
    constexpr void assignments(const ModelType& model, const std::size_t input,
                               const SwitchPosition position, Visitor visitor) const noexcept {
        visit_multiswitch(model, [&](const std::size_t page, const std::size_t button,
                                     const Condition condition, const std::string_view text) {
            if (condition.index() == input && (matching(condition) & bit(position))) {
                visitor(page, button, text);
            }
        });
    }

    template <typename ModelType, typename Visitor>
    constexpr void references(const ModelType& model, const std::size_t input,
                              const SwitchPosition position, Visitor visitor) const noexcept {
        if (locked_[input] & bit(position)) {
            assignments(model, input, position, [&](const auto page, const auto button, const auto) {
                const std::array<char, 3> name{
                    'M', static_cast<char>('1' + page), static_cast<char>('1' + button)};
                visitor(std::string_view{name.data(), name.size()});
            });
        }
        if (!(used_[input] & bit(position))) return;
        static_assert(input_count <= 64 && channel_count <= 64 && logical_switch_count <= 64);
        std::array<std::uint64_t, 4> seen{};
        visit_kernel(model, [&](const KernelUse kind, const std::size_t index,
                                 const std::size_t source, const Positions positions) {
            if (source != input || !(positions & bit(position))) return;
            auto& indices = seen[std::to_underlying(kind)];
            const auto mask = std::uint64_t{1} << index;
            if (indices & mask) return;
            indices |= mask;
            if (kind == KernelUse::arming) {
                visitor("ARM");
                return;
            }
            const auto number = index + 1;
            const std::string_view prefix = kind == KernelUse::input ? "I"
                                          : kind == KernelUse::channel ? "CH" : "V";
            std::array<char, 4> name{};
            std::ranges::copy(prefix, name.begin());
            auto length = prefix.size();
            if (number >= 10) name[length++] = static_cast<char>('0' + number / 10);
            name[length++] = static_cast<char>('0' + number % 10);
            visitor(std::string_view{name.data(), length});
        });
    }

    template <typename ModelType>
    [[nodiscard]] constexpr std::string_view suffix(const ModelType& model, const std::size_t input,
                                                    const SwitchPosition position, Suffix& buffer) const noexcept {
        std::size_t size{};
        bool more{};
        references(model, input, position, [&](const std::string_view reference) {
            if (size != 0) {
                more = true;
                return;
            }
            buffer[size++] = '/';
            std::ranges::copy(reference, buffer.begin() + 1);
            size += reference.size();
        });
        if (more) buffer[size++] = '+';
        return {buffer.data(), size};
    }

    template <typename ModelType>
    [[nodiscard]] constexpr std::string_view display_text(const ModelType& model,
                                                          const std::size_t input,
                                                          const SwitchPosition position,
                                                          const bool locked) const noexcept {
        if (locked) {
            std::string_view text;
            assignments(model, input, position, [&](const auto, const auto, const auto label) {
                if (text.empty()) text = label;
            });
            return text.empty() ? "MS" : text;
        }
        if constexpr (features::switch_labels) {
            const auto& labels = model.switch_labels;
            const auto text = switch_label_text(labels.position_text[SwitchLabels::key(input, position)]);
            return text.empty() ? switch_label_text(labels.text[input]) : text;
        }
        return {};
    }

  private:
    template <typename ModelType, typename Visitor>
    constexpr void visit_kernel(const ModelType& model, Visitor visitor) const noexcept {
        const auto source = [&](const KernelUse kind, const std::size_t index, const Source stored) {
            const auto resolved = resolve_source(stored, analogs_, switches_);
            if (resolved.kind == SourceKind::switch_position && resolved.index < physical_switch_count) {
                visitor(kind, index, resolved.index, available_[resolved.index]);
            }
        };
        const auto condition = [&](const KernelUse kind, const std::size_t index, const Condition value) {
            if (value.enabled() && value.index() < physical_switch_count) {
                visitor(kind, index, value.index(), matching(value));
            }
        };
        const auto lines = [&](const auto& entries, const KernelUse kind, const std::size_t limit) {
            for (const auto& line : entries) {
                if (line.destination >= limit) continue;
                source(kind, line.destination, line.source);
                condition(kind, line.destination, line.condition);
            }
        };
        lines(model.inputs, KernelUse::input, input_count);
        lines(model.mixes, KernelUse::channel, channel_count);
        if (model.elrs_arming.switch_mode) {
            condition(KernelUse::arming, 0, model.elrs_arming.condition);
        }
        for (std::size_t i{}; i < model.logical_switches.size(); ++i) {
            const auto& line = model.logical_switches[i];
            if (line.function == LogicalFunction::disabled) continue;
            if (coretx::detail::boolean_function(line.function)) {
                condition(KernelUse::logical, i, {true, line.a, line.position_a, line.inverted_a});
                condition(KernelUse::logical, i, {true, line.b, line.position_b, line.inverted_b});
            } else {
                source(KernelUse::logical, i, comparison_source(line.a));
            }
        }
    }

    [[nodiscard]] static constexpr Positions bit(const SwitchPosition position) noexcept {
        return static_cast<Positions>(1U << (static_cast<int>(position) + 1));
    }

    [[nodiscard]] constexpr Positions matching(const Condition condition) const noexcept {
        if (!condition.enabled() || condition.index() >= physical_switch_count ||
            !valid_switch_position(condition.position())) return 0;
        const auto available = available_[condition.index()];
        const auto target = bit(condition.position());
        if (!(switches_ & (1U << condition.index())) && condition.position() > SwitchPosition::down) {
            return 0;
        }
        return static_cast<Positions>(available & (condition.inverted() ? ~target : target));
    }

    template <typename ModelType, typename Visitor>
    static constexpr void visit_multiswitch(const ModelType& model, Visitor visitor) noexcept {
        if constexpr (features::multiswitch) {
            for (std::size_t page{}; page < model.multiswitch.size(); ++page) {
                const auto& settings = model.multiswitch[page];
                if (settings.address < 0) continue;
                for (std::size_t button{}; button < multiswitch_buttons(settings.layout); ++button) {
                    const auto condition = settings.controls[button].condition();
                    if (condition.enabled() && condition.index() < physical_switch_count) {
                        visitor(page, button, condition, switch_label_text(settings.labels[button]));
                    }
                }
            }
        }
    }

    std::array<Positions, physical_switch_count> available_{}, used_{}, locked_{};
    std::uint32_t analogs_{}, switches_{};
};

template <typename ModelType, typename Diagnostics>
[[nodiscard]] constexpr std::size_t switch_label_pages(const ModelType& model,
                                                        const Diagnostics& diagnostics) noexcept {
    if constexpr (features::switch_labels) {
        if (model.switch_labels.enabled) {
            const auto rows = SwitchLabelUsage{model, diagnostics}.size();
            return (rows + switch_labels_per_page - 1) / switch_labels_per_page;
        }
    }
    return 0;
}

} // namespace coretx::firmware
