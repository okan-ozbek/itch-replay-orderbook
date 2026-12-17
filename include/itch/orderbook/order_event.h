#ifndef ITCH_REPLAY_ORDERBOOK_ORDER_EVENT_H
#define ITCH_REPLAY_ORDERBOOK_ORDER_EVENT_H

#include <cstddef>
#include <span>
#include <variant>

#include <itch/orderbook/order.h>

namespace itch {

struct OrderQuantityChange
{
    OrderReference reference;
    Quantity shares;
};

struct OrderReplacement
{
    OrderReference old_reference;
    OrderReference new_reference;
    Quantity shares;
    Price price;
};

struct OrderExecuted
{
    OrderQuantityChange change;
};

struct OrderCanceled
{
    OrderQuantityChange change;
};

struct OrderDeleted
{
    OrderReference reference;
};

using OrderEvent = std::variant<Order, OrderExecuted, OrderCanceled, OrderDeleted, OrderReplacement>;

// Assign one dense reference to each original reference across the complete workload.
std::size_t remap_order_references(const std::span<OrderEvent> events);

} // namespace itch

#endif // ITCH_REPLAY_ORDERBOOK_ORDER_EVENT_H
