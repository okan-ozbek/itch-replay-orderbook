#ifndef ITCH_REPLAY_ORDERBOOK_ORDER_EVENT_H
#define ITCH_REPLAY_ORDERBOOK_ORDER_EVENT_H

#include <concepts>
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

template <typename Book>
concept OrderEventBook = requires (
    Book& book,
    const Order& order,
    const OrderReference reference,
    const Quantity quantity,
    const Price price
) {
    { book.add(order) } -> std::same_as<void>;
    { book.execute(reference, quantity) } -> std::same_as<void>;
    { book.cancel(reference, quantity) } -> std::same_as<void>;
    { book.remove(reference) } -> std::same_as<void>;
    { book.replace(reference, reference, quantity, price) } -> std::same_as<void>;
};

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

template <OrderEventBook Book>
void apply_order_event(const OrderEvent& event, Book& book)
{
    std::visit(detail::ApplyOrderEvent{ book }, event);
}

// Assign one dense reference to each original reference across the complete workload.
std::size_t remap_order_references(const std::span<OrderEvent> events);

} // namespace itch

#endif // ITCH_REPLAY_ORDERBOOK_ORDER_EVENT_H
