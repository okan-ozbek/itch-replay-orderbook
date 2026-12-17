#ifndef ITCH_REPLAY_ORDERBOOK_SORTED_VECTOR_LEVELS_H
#define ITCH_REPLAY_ORDERBOOK_SORTED_VECTOR_LEVELS_H

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include <itch/orderbook/types.h>

namespace itch::detail {

template <typename Orders, template <typename> typename Allocator = std::allocator>
class SortedVectorLevels
{
public:
    using ValueType = std::pair<Price, Orders>;
    using Iterator = std::vector<ValueType, Allocator<ValueType>>::iterator;

    std::pair<Iterator, bool> try_emplace(const Price price)
    {
        const auto level{ lower_bound(price) };

        if (level != m_levels.end() && level->first == price) {
            return { level, false };
        }

        return { m_levels.emplace(level, price, Orders{}), true };
    }

    Iterator find(const Price price)
    {
        const auto level{ lower_bound(price) };
        return level != m_levels.end() && level->first == price ? level : m_levels.end();
    }

    void erase(const Iterator level)
    {
        m_levels.erase(level);
    }

    [[nodiscard]]
    bool empty() const
    {
        return m_levels.empty();
    }

    auto begin() const
    {
        return m_levels.begin();
    }

    Iterator end()
    {
        return m_levels.end();
    }

    auto rbegin() const
    {
        return m_levels.rbegin();
    }

private:
    Iterator lower_bound(const Price price)
    {
        return std::ranges::lower_bound(m_levels, price, {}, &ValueType::first);
    }

    std::vector<ValueType, Allocator<ValueType>> m_levels;
};

} // namespace itch::detail

#endif // ITCH_REPLAY_ORDERBOOK_SORTED_VECTOR_LEVELS_H
