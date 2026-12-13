//
// Created by Okan Özbek on 11/12/2026.
//

#ifndef ITCH_REPLAY_ORDERBOOK_ORDERBOOK_H
#define ITCH_REPLAY_ORDERBOOK_ORDERBOOK_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

#include "order_types.h"
#include "sorted_vector_levels.h"

using Quantity = std::uint32_t;
using BestQuote = std::optional<std::pair<Price, Quantity>>;

struct Order
{
    OrderReference id;
    Quantity quantity;
    Price price;
    Side side;

    void fill(const Quantity fill_quantity)
    {
        if (fill_quantity > quantity) {
            throw std::runtime_error{ "Fill quantity exceeds order quantity" };
        }

        quantity -= fill_quantity;
    }

    [[nodiscard]]
    bool is_filled() const
    {
        return quantity == 0;
    }
};

using Orders = std::vector<Order>;

namespace itch::detail {

template <typename PriceLevels>
class BasicOrderbook
{
public:
    void add(const Order& order)
    {
        if (auto* levels{ levels_for(order.side) }) {
            add_at_level(*levels, order);
        }
    }

    void execute(const OrderReference id, const Quantity quantity)
    {
        reduce_quantity(id, quantity);
    }

    void cancel(const OrderReference id, const Quantity quantity)
    {
        reduce_quantity(id, quantity);
    }

    void remove(const OrderReference id)
    {
        reduce_quantity(id, std::nullopt);
    }

    void replace(
        const OrderReference old_id,
        const OrderReference new_id,
        const Quantity quantity,
        const Price price
    )
    {
        const auto old_order{ m_table.find(old_id) };
        if (old_order == m_table.end()) {
            return;
        }

        if (m_table.contains(new_id)) {
            throw std::runtime_error{ "Replacement order reference already exists" };
        }

        const auto side{ old_order->second.side };
        add({ new_id, quantity, price, side });

        try {
            remove(old_id);
        } catch (...) {
            remove(new_id);
            throw;
        }
    }

    BestQuote best(const Side side) const
    {
        if (side == Side::BID && !m_bids.empty()) {
            return quote_at(*m_bids.rbegin());
        }

        if (side == Side::ASK && !m_asks.empty()) {
            return quote_at(*m_asks.begin());
        }

        return std::nullopt;
    }

    Orders find(const Price price)
    {
        if (const auto bid{ m_bids.find(price) }; bid != m_bids.end()) {
            return bid->second;
        }

        if (const auto ask{ m_asks.find(price) }; ask != m_asks.end()) {
            return ask->second;
        }

        return {};
    }

private:
    using OrderIndex = std::unordered_map<OrderReference, Order>;

    PriceLevels* levels_for(const Side side)
    {
        switch (side) {
        case Side::BID:
            return &m_bids;
        case Side::ASK:
            return &m_asks;
        }

        return nullptr;
    }

    static std::pair<Price, Quantity> quote_at(const typename PriceLevels::value_type& level)
    {
        const auto& [price, orders]{ level };
        std::size_t total{};
        for (const auto& order : orders) {
            total += order.quantity;
        }
        return { price, static_cast<Quantity>(total) };
    }

    void add_at_level(PriceLevels& levels, const Order& order)
    {
        const auto [level, created_level]{ levels.try_emplace(order.price) };
        auto& orders{ level->second };
        const auto previous_size{ orders.size() };

        try {
            orders.push_back(order);
            m_table.insert_or_assign(order.id, order);
        } catch (...) {
            if (orders.size() > previous_size) {
                orders.pop_back();
            }
            if (created_level) {
                levels.erase(level);
            }
            throw;
        }
    }

    void reduce_quantity(const OrderReference id, const std::optional<Quantity> requested_quantity)
    {
        const auto indexed_order{ m_table.find(id) };
        if (indexed_order == m_table.end()) {
            return;
        }

        const auto& order{ indexed_order->second };
        if (auto* levels{ levels_for(order.side) }) {
            reduce_at_level(*levels, indexed_order, requested_quantity.value_or(order.quantity));
        }
    }

    void reduce_at_level(PriceLevels& levels, const OrderIndex::iterator indexed_order, const Quantity quantity)
    {
        auto& order{ indexed_order->second };
        const auto level{ levels.find(order.price) };
        if (level == levels.end()) {
            throw std::logic_error{ "Indexed order has no price level" };
        }

        auto& orders{ level->second };
        if (orders.empty()) {
            throw std::logic_error{ "Price level is empty" };
        }

        const auto resting_order = std::find_if(
            orders.begin(),
            orders.end(),
            [id = indexed_order->first](const Order& candidate) { return candidate.id == id; }
        );
        if (resting_order == orders.end()) {
            throw std::logic_error{ "Indexed order is missing from its price level" };
        }

        order.fill(quantity);
        resting_order->quantity = order.quantity;

        if (order.is_filled()) {
            orders.erase(resting_order);
            if (orders.empty()) {
                levels.erase(level);
            }
            m_table.erase(indexed_order);
        }
    }

    PriceLevels m_bids{};
    PriceLevels m_asks{};
    OrderIndex m_table{};
};

} // namespace itch::detail

using Orderbook = itch::detail::BasicOrderbook<std::map<Price, Orders>>;
using SortedVectorOrderbook = itch::detail::BasicOrderbook<itch::detail::SortedVectorLevels<Orders>>;

#endif //ITCH_REPLAY_ORDERBOOK_ORDERBOOK_H
