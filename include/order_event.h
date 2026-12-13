#ifndef ITCH_REPLAY_ORDERBOOK_ORDER_EVENT_H
#define ITCH_REPLAY_ORDERBOOK_ORDER_EVENT_H

#include <stdexcept>
#include <variant>

#include "itch_decoder.h"
#include "orderbook.h"

namespace itch {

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

inline OrderEvent decode_order_event(const ByteBuffer payload)
{
    if (payload.empty()) {
        throw std::runtime_error{ "Empty ITCH order message" };
    }

    switch (payload.front()) {
    case add_order_type:
    case attributed_add_order_type: {
        const auto [reference, shares, price, side]{ decode_add_order(payload) };

        return Order{
            .id = reference,
            .quantity = shares,
            .price = price,
            .side = side
        };
    }
    case execute_order_type:
        return OrderExecuted{ decode_execute_order(payload) };
    case execute_order_with_price_type: {
        const auto execution{ decode_execute_order_with_price(payload) };

        return OrderExecuted{ { execution.reference, execution.shares } };
    }
    case cancel_order_type:
        return OrderCanceled{ decode_cancel_order(payload) };
    case delete_order_type:
        return OrderDeleted{ decode_delete_order_reference(payload) };
    case replace_order_type:
        return decode_replace_order(payload);
    default:
        throw std::runtime_error{ "Unsupported ITCH message type in replay" };
    }
}

namespace detail {

template <typename Book>
struct ApplyOrderEvent
{
    Book& book;

    void operator()(const Order& order) const
    {
        book.add(order);
    }

    void operator()(const OrderExecuted& event) const
    {
        book.execute(event.change.reference, event.change.shares);
    }

    void operator()(const OrderCanceled& event) const
    {
        book.cancel(event.change.reference, event.change.shares);
    }

    void operator()(const OrderDeleted& event) const
    {
        book.remove(event.reference);
    }

    void operator()(const OrderReplacement& event) const
    {
        book.replace(
            event.old_reference,
            event.new_reference,
            event.shares,
            event.price
        );
    }
};

} // namespace detail

template <typename Book>
void apply_order_event(const OrderEvent& event, Book& book)
{
    std::visit(detail::ApplyOrderEvent{ book }, event);
}

} // namespace itch

#endif // ITCH_REPLAY_ORDERBOOK_ORDER_EVENT_H
