#ifndef ITCH_REPLAY_ORDERBOOK_REPLAY_H
#define ITCH_REPLAY_ORDERBOOK_REPLAY_H

#include <cstddef>
#include <stdexcept>

#include "binary_reader.h"
#include "itch_decoder.h"
#include "orderbook.h"

inline void replay(const ByteBuffer bytes, Orderbook& book)
{
    std::size_t offset{};
    while (offset < bytes.size()) {
        const auto payload{ read_frame(bytes, offset) };
        if (payload.empty()) {
            return;
        }

        switch (payload.front()) {
        case itch::add_order_type: {
            const auto order{ decode_add_order(payload) };
            book.add({
                .id = order.reference,
                .quantity = order.shares,
                .price = order.price,
                .side = order.side,
            });
            break;
        }
        case itch::delete_order_type:
            book.remove(decode_delete_order_reference(payload));
            break;
        case itch::execute_order_type: {
            const auto [reference, shares]{ decode_execute_order(payload) };
            book.execute(reference, shares);
            break;
        }
        case itch::replace_order_type: {
            const auto replacement{ decode_replace_order(payload) };
            book.replace(
                replacement.old_reference,
                replacement.new_reference,
                replacement.shares,
                replacement.price
            );
            break;
        }
        case itch::cancel_order_type: {
            const auto [reference, shares]{ decode_cancel_order(payload) };
            book.cancel(reference, shares);
            break;
        }
        default:
            throw std::runtime_error{ "Unsupported ITCH message type in replay" };
        }
    }
}

#endif // ITCH_REPLAY_ORDERBOOK_REPLAY_H
