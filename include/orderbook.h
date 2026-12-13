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

using Id = std::uint32_t;
using Quantity = std::uint32_t;
using Price = std::uint32_t;

enum class Side : std::uint8_t
{
    BID,
    ASK,
};

struct Order
{
    Id id;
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
    void add(const Order order)
    {
        switch (order.side) {
        case Side::BID:
            m_bids[order.price].push_back(order);
            break;
        case Side::ASK:
            m_asks[order.price].push_back(order);
            break;
        }

        m_table[order.id] = order;
    }

    void execute(const Id id, const Quantity quantity)
    {
        const auto indexed_order{ m_table.find(id) };

        if (indexed_order == m_table.end()) {
            return;
        }

        auto& order{ indexed_order->second };

        const auto apply_fill{
            [&](auto& levels) {
                auto& [level, orders]{
                    *std::find_if(
                        levels.begin(),
                        levels.end(),
                        [price = order.price](const auto& current) { return current.first == price; }
                    )
                };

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
            apply_fill(m_bids);
            break;
        case Side::ASK:
            apply_fill(m_asks);
            break;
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
    std::map<Price, Orders, std::greater<>> m_bids{};
    std::map<Price, Orders, std::less<>> m_asks{};
    std::unordered_map<Id, Order> m_table{};
};

#endif //ITCH_REPLAY_ORDERBOOK_ORDERBOOK_H