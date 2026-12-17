#ifndef ITCH_REPLAY_ORDERBOOK_FLAT_ORDER_INDEX_H
#define ITCH_REPLAY_ORDERBOOK_FLAT_ORDER_INDEX_H

#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include <itch/orderbook/types.h>

namespace itch::detail {

using OrderSlot = std::uint32_t;

inline constexpr OrderSlot no_order_slot{ std::numeric_limits<OrderSlot>::max() };

template <template <typename> typename Allocator>
class FlatOrderIndex
{
    struct Entry
    {
        OrderReference reference{};
        OrderSlot slot{ no_order_slot };
    };

public:
    struct Position
    {
        std::size_t bucket;
        OrderSlot slot;
    };

    [[nodiscard]]
    Position find(const OrderReference reference) const noexcept
    {
        if (m_entries.empty()) [[unlikely]] {
            return { 0, no_order_slot };
        }

        const auto bucket{ find_bucket(m_entries, reference, m_shift) };

        return { bucket, m_entries[bucket].slot };
    }

    [[nodiscard]]
    Position prepare_insert(const OrderReference reference)
    {
        if (m_entries.empty()) [[unlikely]] {
            m_entries.resize(initial_capacity);
            m_size = 0;
            m_shift = initial_shift;
        }
        else if (m_size == m_entries.size() * 3 / 4) {
            grow();
        }

        return find(reference);
    }

    void insert(const std::size_t bucket, const OrderReference reference, const OrderSlot slot) noexcept
    {
        m_entries[bucket] = { reference, slot };
        ++m_size;
    }

    void erase(std::size_t hole) noexcept
    {
        const auto mask{ m_entries.size() - 1 };

        // Move each displaced entry back if its probe sequence crosses the hole.
        for (auto next{ (hole + 1) & mask }; m_entries[next].slot != no_order_slot; next = (next + 1) & mask) {
            const auto home{ home_bucket(m_entries[next].reference, m_shift) };

            if (((hole - home) & mask) < ((next - home) & mask)) {
                m_entries[hole] = m_entries[next];
                hole = next;
            }
        }

        m_entries[hole].slot = no_order_slot;
        --m_size;
    }

private:
    static constexpr std::size_t initial_capacity{ 64 };
    static constexpr unsigned int initial_shift{
        std::numeric_limits<OrderReference>::digits - std::countr_zero(initial_capacity)
    };

    std::vector<Entry, Allocator<Entry>> m_entries{ initial_capacity };
    std::size_t m_size{};
    unsigned int m_shift{ initial_shift };

    [[nodiscard]]
    static std::size_t home_bucket(const OrderReference reference, const unsigned int shift) noexcept
    {
        constexpr OrderReference multiplier{ 0x9E3779B97F4A7C15ULL };
        return (reference * multiplier) >> shift;
    }

    [[nodiscard]]
    static std::size_t find_bucket(
        const std::span<const Entry> entries,
        const OrderReference reference,
        const unsigned int shift
    ) noexcept
    {
        const auto mask{ entries.size() - 1 };
        auto bucket{ home_bucket(reference, shift) };

        while (entries[bucket].slot != no_order_slot && entries[bucket].reference != reference) {
            bucket = (bucket + 1) & mask;
        }

        return bucket;
    }

    void grow()
    {
        if (m_entries.size() > m_entries.max_size() / 2) {
            throw std::length_error{ "Order index is full" };
        }

        std::vector<Entry, Allocator<Entry>> entries(m_entries.size() * 2);
        const auto shift{ m_shift - 1 };

        for (const auto& entry : m_entries) {
            if (entry.slot != no_order_slot) {
                entries[find_bucket(entries, entry.reference, shift)] = entry;
            }
        }

        m_entries = std::move(entries);
        m_shift = shift;
    }
};

} // namespace itch::detail

#endif // ITCH_REPLAY_ORDERBOOK_FLAT_ORDER_INDEX_H
