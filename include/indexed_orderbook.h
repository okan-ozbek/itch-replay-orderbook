#ifndef ITCH_REPLAY_ORDERBOOK_INDEXED_ORDERBOOK_H
#define ITCH_REPLAY_ORDERBOOK_INDEXED_ORDERBOOK_H

#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#include "flat_order_index.h"
#include "orderbook.h"
#include "price_ladder_levels.h"

namespace itch::detail {

template <template <typename> typename Allocator = std::allocator>
class IndexedLadderBook
{
    struct Level
    {
        std::uint64_t quantity{};
        OrderSlot first{ no_order_slot };
        OrderSlot last{ no_order_slot };
    };

    struct RestingOrder
    {
        Order order{};
        OrderSlot previous{ no_order_slot };
        OrderSlot next{ no_order_slot };
    };

    using Levels = PriceLadderLevels<Level, Allocator>;

public:
    void add(const Order& order)
    {
        insert_order(order, "Order reference already exists");
    }

    void execute(const OrderReference reference, const Quantity quantity)
    {
        reduce(reference, quantity);
    }

    void cancel(const OrderReference reference, const Quantity quantity)
    {
        reduce(reference, quantity);
    }

    void remove(const OrderReference reference)
    {
        reduce(reference, std::nullopt);
    }

    void replace(
        const OrderReference old_reference,
        const OrderReference new_reference,
        const Quantity quantity,
        const Price price
    )
    {
        const auto position{ m_index.find(old_reference) };

        if (position.slot == no_order_slot) {
            return;
        }

        const auto side{ m_orders[position.slot].order.side };
        insert_order({ new_reference, quantity, price, side }, "Replacement order reference already exists");

        try {
            remove(old_reference);
        }
        catch (...) {
            remove(new_reference);
            throw;
        }
    }

    [[nodiscard]]
    BestQuote best(const Side side) const
    {
        if (const auto* levels{ levels_for(side) }) {
            if (const auto* level{ levels->best_level(side) }) {
                return std::pair{ level->first, static_cast<Quantity>(level->second.quantity) };
            }
        }

        return std::nullopt;
    }

    [[nodiscard]]
    BookOrders<Allocator> find(const Price price)
    {
        if (const auto bid{ m_bids.find(price) }; bid != m_bids.end()) {
            return orders_at(bid->second);
        }

        if (const auto ask{ m_asks.find(price) }; ask != m_asks.end()) {
            return orders_at(ask->second);
        }

        return {};
    }

private:
    Levels m_bids;
    Levels m_asks;
    FlatOrderIndex<Allocator> m_index;
    std::vector<RestingOrder, Allocator<RestingOrder>> m_orders;
    OrderSlot m_free{ no_order_slot };

    [[nodiscard]]
    Levels* levels_for(const Side side) noexcept
    {
        return const_cast<Levels*>(std::as_const(*this).levels_for(side));
    }

    [[nodiscard]]
    const Levels* levels_for(const Side side) const noexcept
    {
        switch (side) {
        case Side::BID:
            return &m_bids;
        case Side::ASK:
            return &m_asks;
        }

        return nullptr;
    }

    void insert_order(const Order& order, const char* duplicate_error)
    {
        auto* levels{ levels_for(order.side) };

        if (!levels) {
            return;
        }

        const auto position{ m_index.prepare_insert(order.id) };

        if (position.slot != no_order_slot) {
            throw std::runtime_error{ duplicate_error };
        }

        const auto slot{ claim_slot(order) };

        try {
            auto& level{ levels->try_emplace(order.price).first->second };
            m_orders[slot].previous = level.last;

            if (level.last == no_order_slot) {
                level.first = slot;
            }
            else {
                m_orders[level.last].next = slot;
            }

            level.last = slot;
            level.quantity += order.quantity;
        }
        catch (...) {
            release_slot(slot);
            throw;
        }

        m_index.insert(position.bucket, order.id, slot);
    }

    [[nodiscard]]
    OrderSlot claim_slot(const Order& order)
    {
        if (m_free != no_order_slot) {
            const auto slot{ m_free };

            m_free = m_orders[slot].next;
            m_orders[slot] = { order };

            return slot;
        }

        if (m_orders.size() >= no_order_slot) {
            throw std::length_error{ "Order storage is full" };
        }

        const auto slot{ static_cast<OrderSlot>(m_orders.size()) };

        m_orders.push_back({ order });

        return slot;
    }

    void release_slot(const OrderSlot slot) noexcept
    {
        m_orders[slot].next = m_free;
        m_free = slot;
    }

    void reduce(const OrderReference reference, const std::optional<Quantity> requested)
    {
        const auto position{ m_index.find(reference) };

        if (position.slot == no_order_slot) {
            return;
        }

        auto& resting{ m_orders[position.slot] };
        auto& order{ resting.order };
        auto& levels{ *levels_for(order.side) };
        const auto level{ levels.find(order.price) };

        if (level == levels.end()) {
            throw std::logic_error{ "Indexed order has no price level" };
        }

        const auto quantity{ requested.value_or(order.quantity) };

        order.fill(quantity);
        level->second.quantity -= quantity;

        if (order.is_filled()) {
            unlink(level->second, resting);

            if (level->second.first == no_order_slot) {
                levels.erase(level);
            }

            m_index.erase(position.bucket);
            release_slot(position.slot);
        }
    }

    void unlink(Level& level, const RestingOrder& resting) noexcept
    {
        if (resting.previous == no_order_slot) {
            level.first = resting.next;
        }
        else {
            m_orders[resting.previous].next = resting.next;
        }

        if (resting.next == no_order_slot) {
            level.last = resting.previous;
        }
        else {
            m_orders[resting.next].previous = resting.previous;
        }
    }

    [[nodiscard]]
    BookOrders<Allocator> orders_at(const Level& level) const
    {
        BookOrders<Allocator> orders;

        for (auto slot{ level.first }; slot != no_order_slot; slot = m_orders[slot].next) {
            orders.push_back(m_orders[slot].order);
        }

        return orders;
    }
};

} // namespace itch::detail

using IndexedLadderOrderbook = itch::detail::IndexedLadderBook<>;

#endif // ITCH_REPLAY_ORDERBOOK_INDEXED_ORDERBOOK_H
