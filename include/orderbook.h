//
// Created by Okan Özbek on 11/12/2026.
//

#ifndef ITCH_REPLAY_ORDERBOOK_ORDERBOOK_H
#define ITCH_REPLAY_ORDERBOOK_ORDERBOOK_H

#include <map>
#include <numeric>
#include <unordered_map>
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
        if (order.side == Side::BID) {
            m_bids[order.price].push_back(order);
        }

        if (order.side == Side::ASK) {
            m_asks[order.price].push_back(order);
        }

        m_table[order.id] = order;
    }

    void execute(const Id id, const Quantity quantity)
    {
        if (const auto it{ m_table.find(id) }; it != m_table.end()) {
            auto& order{ it->second };

            order.fill(quantity);

            if (order.is_filled()) {
                if (order.side == Side::BID) {
                    auto& orders{ m_bids[order.price] };

                    std::erase_if(
                        orders,
                        [&](const auto& o) { return o.id == id; }
                    );

                    if (orders.empty()) {
                        m_bids.erase(order.price);
                    }
                }

                if (order.side == Side::ASK) {
                    auto& orders{ m_asks[order.price] };

                    std::erase_if(
                        orders,
                        [&](const auto& o) { return o.id == id; }
                    );

                    if (orders.empty()) {
                        m_asks.erase(order.price);
                    }
                }

                m_table.erase(it);
            }
        }
    }

    std::pair<Quantity, Price> best(const Side side)
    {
        auto tally{
            [&](const auto& orders) {
                auto total{ 0uz };
                for (const auto& order : orders) {
                    total += order.quantity;
                }

                return total;
            }
        };

        if (side == Side::BID) {
            const auto& [price, orders]{ *m_bids.begin() };

            return { price, tally(orders) };
        }

        if (side == Side::ASK) {
            const auto& [price, orders]{ *m_asks.begin() };

            return { price, tally(orders) };
        }

        return { 0, 0 };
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