#ifndef ITCH_REPLAY_ORDERBOOK_APPLY_ORDER_EVENT_H
#define ITCH_REPLAY_ORDERBOOK_APPLY_ORDER_EVENT_H

#include <concepts>
#include <variant>

#include <itch/orderbook/order_event.h>

namespace itch {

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

} // namespace itch

#endif // ITCH_REPLAY_ORDERBOOK_APPLY_ORDER_EVENT_H
