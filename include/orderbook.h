//
// Created by Okan Özbek on 11/12/2026.
//

#ifndef ITCH_REPLAY_ORDERBOOK_ORDERBOOK_H
#define ITCH_REPLAY_ORDERBOOK_ORDERBOOK_H

#include <map>

using Quantity = std::uint32_t;
using Price = std::uint32_t;

class Orderbook
{
public:
    enum class Side : std::uint8_t
    {
        BID,
        ASK,
    };

    void add(const Price price, const Quantity quantity, const Side side)
    {
        if (quantity == 0) {
            return;
        }

        if (side == Side::ASK) {
            m_asks[price] += quantity;
        }

        if (side == Side::BID) {
            m_bids[price] += quantity;
        }
    }

    std::pair<Price, Quantity> best(const Side side)
    {
        if (side == Side::ASK) {
            if (m_asks.empty()) {
                return { 0, 0 };
            }

            const auto [price, quantity]{ *m_asks.begin() };

            return { price, quantity };
        }

        if (side == Side::BID) {
            if (m_bids.empty()) {
                return { 0, 0 };
            }

            const auto [price, quantity]{ *m_bids.begin() };

            return { price, quantity };
        }

        return { 0, 0 };
    }

    Quantity find(const Price price)
    {
        if (m_bids.contains(price)) {
            return m_bids[price];
        }

        return 0;
    }

private:
    std::map<Price, Quantity, std::greater<>> m_bids{};
    std::map<Price, Quantity, std::less<>> m_asks{};
};

#endif //ITCH_REPLAY_ORDERBOOK_ORDERBOOK_H