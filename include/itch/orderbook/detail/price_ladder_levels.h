#ifndef ITCH_REPLAY_ORDERBOOK_PRICE_LADDER_LEVELS_H
#define ITCH_REPLAY_ORDERBOOK_PRICE_LADDER_LEVELS_H

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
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

            const bool created{ !occupied(*slot) };

            if (created) {
                m_occupancy[*slot / bits_per_word] |= mask_for(*slot);
                ++m_occupied_count;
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
        m_occupancy[slot / bits_per_word] &= ~mask_for(slot);
        --m_occupied_count;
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
    std::size_t m_occupied_count{};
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
        m_occupied_count = 0;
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
        if (m_occupied_count == 0 || m_levels.empty()) {
            return nullptr;
        }

        const auto nonzero = [](const Word word) { return word != 0; };

        if (side == Side::BID) {
            const auto word{ std::find_if(m_occupancy.rbegin(), m_occupancy.rend(), nonzero) };
            const auto index{ static_cast<std::size_t>(std::prev(word.base()) - m_occupancy.begin()) };
            const auto bit{ bits_per_word - 1 - static_cast<std::size_t>(std::countl_zero(*word)) };
            return &m_levels[index * bits_per_word + bit];
        }

        const auto word{ std::find_if(m_occupancy.begin(), m_occupancy.end(), nonzero) };
        const auto index{ static_cast<std::size_t>(word - m_occupancy.begin()) };
        const auto bit{ static_cast<std::size_t>(std::countr_zero(*word)) };
        return &m_levels[index * bits_per_word + bit];
    }
};

} // namespace itch::detail

#endif // ITCH_REPLAY_ORDERBOOK_PRICE_LADDER_LEVELS_H
