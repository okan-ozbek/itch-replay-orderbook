#ifndef ITCH_REPLAY_ORDERBOOK_DENSE_ORDER_INDEX_H
#define ITCH_REPLAY_ORDERBOOK_DENSE_ORDER_INDEX_H

#include <itch/orderbook/detail/flat_order_index.h>

namespace itch::detail {

// For preprocessed input whose order references are in [0, reference_count).
template <template <typename> typename Allocator>
class DenseOrderIndex
{
public:
    using Position = FlatOrderIndex<Allocator>::Position;

    explicit DenseOrderIndex(const std::size_t reference_count)
        : m_slots(reference_count, no_order_slot)
    {
    }

    [[nodiscard]]
    Position find(const OrderReference reference) const noexcept
    {
        return reference < m_slots.size()
            ? Position{ static_cast<std::size_t>(reference), m_slots[reference] }
            : Position{ 0, no_order_slot };
    }

    [[nodiscard]]
    Position prepare_insert(const OrderReference reference) const
    {
        if (reference >= m_slots.size()) {
            throw std::out_of_range{ "Order reference is outside the dense index" };
        }

        return { static_cast<std::size_t>(reference), m_slots[reference] };
    }

    void insert(const std::size_t bucket, OrderReference, const OrderSlot slot) noexcept
    {
        m_slots[bucket] = slot;
    }

    void erase(const std::size_t bucket) noexcept
    {
        m_slots[bucket] = no_order_slot;
    }

private:
    std::vector<OrderSlot, Allocator<OrderSlot>> m_slots;
};

} // namespace itch::detail

#endif // ITCH_REPLAY_ORDERBOOK_DENSE_ORDER_INDEX_H
