#ifndef ITCH_REPLAY_ORDERBOOK_ORDER_H
#define ITCH_REPLAY_ORDERBOOK_ORDER_H

#include <stdexcept>

#include <itch/orderbook/types.h>

namespace itch {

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

} // namespace itch

#endif // ITCH_REPLAY_ORDERBOOK_ORDER_H
