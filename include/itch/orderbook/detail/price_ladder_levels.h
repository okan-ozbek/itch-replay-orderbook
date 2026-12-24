#ifndef ITCH_REPLAY_ORDERBOOK_PRICE_LADDER_LEVELS_H
#define ITCH_REPLAY_ORDERBOOK_PRICE_LADDER_LEVELS_H

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <itch/orderbook/types.h>

namespace itch::detail {

inline constexpr Price ladder_min_price{ 0 };
inline constexpr Price ladder_max_price{ 5'000'000 };
inline constexpr Price ladder_tick_size{ 100 };

template <typename Orders, template <typename> typename Allocator>
using MapLevels = std::map<Price, Orders, std::less<Price>, Allocator<std::pair<const Price, Orders>>>;

template <typename Orders, template <typename> typename Allocator = std::allocator>
class PriceLadderLevels
{
    using Fallback = MapLevels<Orders, Allocator>;
    using Word = std::uint64_t;

    static constexpr std::size_t bits_per_word{ 64 };
    static constexpr std::size_t slot_count{ (ladder_max_price.units - ladder_min_price.units) / ladder_tick_size.units + 1 };
    static constexpr std::size_t word_count{ (slot_count + bits_per_word - 1) / bits_per_word };
    static constexpr std::size_t summary_word_count{ (word_count + bits_per_word - 1) / bits_per_word };

    static_assert(summary_word_count <= bits_per_word);

public:
    using ValueType = Fallback::value_type;

    struct Iterator
    {
        ValueType* level{};
        Fallback::iterator fallback{};

        ValueType* operator->() const
        {
            return level;
        }

        bool operator==(const Iterator& other) const
        {
            return level == other.level;
        }
    };

    PriceLadderLevels()
    {
        initialize_grid();
    }

    std::pair<Iterator, bool> try_emplace(const Price price)
    {
        if (const auto slot{ slot_for(price) }) {
            if (m_levels.empty()) [[unlikely]] {
                initialize_grid();
            }

            const auto word_index{ *slot / bits_per_word };
            auto& word{ m_occupancy[word_index] };
            const auto mask{ mask_for(*slot) };
            const bool created{ (word & mask) == 0 };

            if (created) {
                if (word == 0) {
                    const auto summary_index{ word_index / bits_per_word };
                    m_summary[summary_index] |= mask_for(word_index);
                    m_nonempty_summary_words |= mask_for(summary_index);
                }

                word |= mask;
            }

            return { { &m_levels[*slot], m_fallback.end() }, created };
        }

        const auto [level, created]{ m_fallback.try_emplace(price) };

        return { { &*level, level }, created };
    }

    Iterator find(const Price price)
    {
        if (const auto slot{ slot_for(price) }) {
            return !m_levels.empty() && occupied(*slot) ? Iterator{ &m_levels[*slot], m_fallback.end() } : end();
        }

        const auto level{ m_fallback.find(price) };

        return level != m_fallback.end() ? Iterator{ &*level, level } : end();
    }

    Iterator end() const
    {
        return {};
    }

    void erase(const Iterator level)
    {
        if (level.fallback != m_fallback.end()) {
            m_fallback.erase(level.fallback);
            return;
        }

        const auto slot{ static_cast<std::size_t>(level.level - m_levels.data()) };

        level->second = Orders{};

        const auto word_index{ slot / bits_per_word };
        auto& word{ m_occupancy[word_index] };
        
        word &= ~mask_for(slot);

        if (word == 0) {
            const auto summary_index{ word_index / bits_per_word };
            auto& summary{ m_summary[summary_index] };

            summary &= ~mask_for(word_index);

            if (summary == 0) {
                m_nonempty_summary_words &= ~mask_for(summary_index);
            }
        }
    }

    const ValueType* best_level(const Side side) const
    {
        const auto* ladder{ best_ladder_level(side) };

        if (m_fallback.empty()) {
            return ladder;
        }

        const auto* fallback{ side == Side::BID ? &*m_fallback.rbegin() : &*m_fallback.begin() };

        if (ladder && (side == Side::BID ? ladder->first > fallback->first : ladder->first < fallback->first)) {
            return ladder;
        }

        return fallback;
    }

private:
    std::vector<ValueType, Allocator<ValueType>> m_levels;
    std::array<Word, word_count> m_occupancy{};
    // Each summary bit represents a nonempty word in the bitmap below it.
    std::array<Word, summary_word_count> m_summary{};
    Word m_nonempty_summary_words{};
    Fallback m_fallback;

    void initialize_grid()
    {
        decltype(m_levels) grid{ m_levels.get_allocator() };

        grid.reserve(slot_count);

        for (std::size_t slot{}; slot < slot_count; ++slot) {
            const Price price{ ladder_min_price.units + static_cast<std::uint32_t>(slot) * ladder_tick_size.units };
            grid.emplace_back(price, Orders{});
        }

        m_levels.swap(grid);
        m_occupancy.fill(0);
        m_summary.fill(0);
        m_nonempty_summary_words = 0;
    }

    static std::optional<std::size_t> slot_for(const Price price)
    {
        if (price < ladder_min_price || price > ladder_max_price) {
            return std::nullopt;
        }

        const auto offset{ price.units - ladder_min_price.units };

        if (offset % ladder_tick_size.units != 0) {
            return std::nullopt;
        }

        return offset / ladder_tick_size.units;
    }

    static Word mask_for(const std::size_t slot)
    {
        return Word{ 1 } << (slot % bits_per_word);
    }

    [[nodiscard]]
    bool occupied(const std::size_t slot) const
    {
        return (m_occupancy[slot / bits_per_word] & mask_for(slot)) != 0;
    }

    [[nodiscard]]
    const ValueType* best_ladder_level(const Side side) const
    {
        if (m_nonempty_summary_words == 0 || m_levels.empty()) {
            return nullptr;
        }

        const auto best_bit = [side](const Word word) {
            return side == Side::BID
                ? bits_per_word - 1 - static_cast<std::size_t>(std::countl_zero(word))
                : static_cast<std::size_t>(std::countr_zero(word));
        };

        const auto summary_index{ best_bit(m_nonempty_summary_words) };
        const auto word_index{ summary_index * bits_per_word + best_bit(m_summary[summary_index]) };
        const auto slot{ word_index * bits_per_word + best_bit(m_occupancy[word_index]) };
        return &m_levels[slot];
    }
};

} // namespace itch::detail

#endif // ITCH_REPLAY_ORDERBOOK_PRICE_LADDER_LEVELS_H
