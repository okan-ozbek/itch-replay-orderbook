//
// Created by Okan Özbek on 11/12/2026.
//

#ifndef ITCH_REPLAY_ORDERBOOK_ORDERBOOK_H
#define ITCH_REPLAY_ORDERBOOK_ORDERBOOK_H

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

#include "order_types.h"

using Quantity = std::uint32_t;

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

class Orderbook
{
public:
    void add(const Order& order)
    {
        const auto add_at_level = [&](auto& levels) {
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
        };

        switch (order.side) {
        case Side::BID:
            add_at_level(m_bids);
            break;
        case Side::ASK:
            add_at_level(m_asks);
            break;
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

    std::optional<std::pair<Quantity, Price>> best(const Side side)
    {
        auto total{
            [&](const auto& orders) {
                auto count{ 0uz };
                for (const auto& order : orders) {
                    count += order.quantity;
                }

                return count;
            }
        };

        if (
            (side == Side::BID && m_bids.empty()) ||
            (side == Side::ASK && m_asks.empty())
        ) {
            return std::nullopt;
        }

        if (side == Side::BID) {
            const auto& [price, orders]{ *m_bids.begin() };

            return std::make_pair(price, total(orders));
        }

        if (side == Side::ASK) {
            const auto& [price, orders]{ *m_asks.begin() };

            return std::make_pair(price, total(orders));
        }

        return std::nullopt;
    }

    Orders find(const Price price)
    {
        if (const auto bid_it{ m_bids.find(price) }; bid_it != m_bids.end()) {
            const auto& [bid_price, orders]{ *bid_it };

            return orders;
        }

        if (const auto ask_it{ m_asks.find(price) }; ask_it != m_asks.end()) {
            const auto& [ask_price , orders]{ *ask_it };


            return orders;
        }

        return {};
    }

private:
    void reduce_quantity(const OrderReference id, const std::optional<Quantity> requested_quantity)
    {
        const auto indexed_order{ m_table.find(id) };

        if (indexed_order == m_table.end()) {
            return;
        }

        auto& order{ indexed_order->second };
        const auto quantity{ requested_quantity.value_or(order.quantity) };

        const auto reduce_at_level{
            [&](auto& levels) {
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
                    [id](const Order& candidate) { return candidate.id == id; }
                );

                if (resting_order == orders.end()) {
                    throw std::logic_error{ "Indexed order is missing from its price level" };
                }

                order.fill(quantity);
                resting_order->quantity = order.quantity;

                if (!order.is_filled()) {
                    return;
                }

                orders.erase(resting_order);

                if (orders.empty()) {
                    levels.erase(level);
                }

                m_table.erase(indexed_order);
            }
        };

        switch (order.side) {
        case Side::BID:
            reduce_at_level(m_bids);
            break;
        case Side::ASK:
            reduce_at_level(m_asks);
            break;
        }
    }

    std::map<Price, Orders, std::greater<>> m_bids{};
    std::map<Price, Orders, std::less<>> m_asks{};
    std::unordered_map<OrderReference, Order> m_table{};
};

#endif //ITCH_REPLAY_ORDERBOOK_ORDERBOOK_H