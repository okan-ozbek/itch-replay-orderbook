#ifndef ITCH_REPLAY_ORDERBOOK_REPLAY_H
#define ITCH_REPLAY_ORDERBOOK_REPLAY_H

#include <cstddef>
#include <stdexcept>
#include <string>
#include <unordered_map>

#include "binary_reader.h"
#include "itch_decoder.h"
#include "orderbook.h"

struct SymbolOrderbook
{
    std::string symbol;
    Orderbook book;
};

using SymbolOrderbooks = std::unordered_map<StockLocate, SymbolOrderbook>;

namespace itch::detail {

inline void apply_order_message(const ByteBuffer payload, Orderbook& book)
{
    switch (payload.front()) {
    case itch::add_order_type:
    case itch::attributed_add_order_type: {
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
    case itch::execute_order_with_price_type: {
        const auto execution{ decode_execute_order_with_price(payload) };
        book.execute(execution.reference, execution.shares);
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

template <typename Apply>
inline void replay_frames(const ByteBuffer bytes, Apply apply)
{
    std::size_t offset{};
    while (offset < bytes.size()) {
        const auto payload{ read_frame(bytes, offset) };
        if (payload.empty()) {
            return;
        }

        if (payload.front() == itch::system_event_type) {
            validate_system_event(payload);
        } else {
            apply(payload);
        }
    }
}

} // namespace itch::detail

inline void replay(const ByteBuffer bytes, Orderbook& book)
{
    itch::detail::replay_frames(bytes, [&](const ByteBuffer payload) {
        itch::detail::apply_order_message(payload, book);
    });
}

inline void replay(const ByteBuffer bytes, SymbolOrderbooks& books)
{
    itch::detail::replay_frames(bytes, [&](const ByteBuffer payload) {
        if (payload.front() == itch::stock_directory_type) {
            const auto directory{ decode_stock_directory(payload) };
            const auto [entry, inserted]{
                books.try_emplace(directory.locate, SymbolOrderbook{ std::string{ directory.symbol }, {} })
            };
            if (!inserted && entry->second.symbol != directory.symbol) {
                throw std::runtime_error{ "Conflicting ITCH Stock Directory entry" };
            }
            return;
        }

        const auto entry{ books.find(decode_stock_locate(payload)) };
        if (entry == books.end()) {
            throw std::runtime_error{ "ITCH message has no Stock Directory entry for its stock locate" };
        }

        itch::detail::apply_order_message(payload, entry->second.book);
    });
}

#endif // ITCH_REPLAY_ORDERBOOK_REPLAY_H
