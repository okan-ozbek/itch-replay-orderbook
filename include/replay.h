#ifndef ITCH_REPLAY_ORDERBOOK_REPLAY_H
#define ITCH_REPLAY_ORDERBOOK_REPLAY_H

#include <algorithm>
#include <bitset>
#include <cstddef>
#include <format>
#include <istream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "binary_reader.h"
#include "itch_decoder.h"
#include "orderbook.h"

struct SymbolOrderbook
{
    std::string symbol;
    Orderbook book;
};

using SymbolOrderbooks = std::unordered_map<StockLocate, SymbolOrderbook>;

struct BookCheckpoint
{
    ItchTimestamp time;
    BestQuote bid;
    BestQuote ask;
};

struct SymbolReplayResult
{
    Orderbook book;
    std::vector<BookCheckpoint> checkpoints;
};

namespace itch::detail {

inline void apply_order_message(const ByteBuffer payload, Orderbook& book)
{
    switch (payload.front()) {
    case add_order_type:
    case attributed_add_order_type: {
        const auto [reference, shares, price, side]{ decode_add_order(payload) };

        book.add({
            .id = reference,
            .quantity = shares,
            .price = price,
            .side = side,
        });

        break;
    }
    case delete_order_type:
        book.remove(decode_delete_order_reference(payload));
        break;
    case execute_order_type: {
        const auto [reference, shares]{ decode_execute_order(payload) };

        book.execute(reference, shares);

        break;
    }
    case execute_order_with_price_type: {
        const auto execution{ decode_execute_order_with_price(payload) };

        book.execute(execution.reference, execution.shares);

        break;
    }
    case replace_order_type: {
        const auto [old_reference, new_reference, shares, price]{ decode_replace_order(payload) };

        book.replace(
            old_reference,
            new_reference,
            shares,
            price
        );

        break;
    }
    case cancel_order_type: {
        const auto [reference, shares]{ decode_cancel_order(payload) };

        book.cancel(reference, shares);

        break;
    }
    default:
        throw std::runtime_error{ "Unsupported ITCH message type in replay" };
    }
}

template <typename Input, typename Apply>
void replay_frames(Input& input, Apply apply)
{
    for_each_frame(input, [&](const ByteBuffer payload) {
        if (payload.front() == itch::system_event_type) {
            validate_system_event(payload);
        } else {
            apply(payload);
        }
    });
}

inline bool is_displayed_order_update(const std::byte type)
{
    switch (type) {
    case add_order_type:
    case attributed_add_order_type:
    case execute_order_type:
    case execute_order_with_price_type:
    case cancel_order_type:
    case delete_order_type:
    case replace_order_type:
        return true;
    case std::byte{ 'B' }: // Broken Trade
    case std::byte{ 'H' }: // Stock Trading Action
    case std::byte{ 'I' }: // Net Order Imbalance Indicator
    case std::byte{ 'J' }: // LULD Auction Collar
    case std::byte{ 'K' }: // Quoting Period Update
    case std::byte{ 'L' }: // Market Participant Position
    case std::byte{ 'N' }: // Retail Price Improvement Indicator
    case std::byte{ 'O' }: // Direct Listing with Capital Raise Price Discovery
    case std::byte{ 'P' }: // Non-Cross Trade
    case std::byte{ 'Q' }: // Cross Trade
    case std::byte{ 'V' }: // Market-Wide Circuit Breaker Decline Levels
    case std::byte{ 'W' }: // Market-Wide Circuit Breaker Status
    case std::byte{ 'Y' }: // Reg SHO Restriction
    case std::byte{ 'h' }: // Operational Halt
        return false;
    default:
        throw std::runtime_error{
            std::format("Unsupported ITCH message type in replay (0x{:02X})", std::to_integer<unsigned int>(type))
        };
    }
}

} // namespace itch::detail

inline void replay(const ByteBuffer bytes, Orderbook& book)
{
    itch::detail::replay_frames(bytes, [&](const ByteBuffer payload) {
        itch::detail::apply_order_message(payload, book);
    });
}

inline void replay(std::istream& input, Orderbook& book)
{
    itch::detail::replay_frames(input, [&](const ByteBuffer payload) {
        itch::detail::apply_order_message(payload, book);
    });
}

inline void replay(const ByteBuffer bytes, SymbolOrderbooks& books)
{
    itch::detail::replay_frames(bytes, [&](const ByteBuffer payload) {
        if (payload.front() == itch::stock_directory_type) {
            const auto [locate, symbol]{ decode_stock_directory(payload) };
            const auto [entry, inserted]{
                books.try_emplace(locate, SymbolOrderbook{ std::string{ symbol }, {} })
            };

            if (!inserted && entry->second.symbol != symbol) {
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

inline SymbolReplayResult replay_symbol(
    std::istream& input,
    const std::string_view symbol,
    std::vector<ItchTimestamp> checkpoint_times
)
{
    constexpr std::size_t locate_count{ std::numeric_limits<StockLocate>::max() + std::size_t{ 1 } };

    std::bitset<locate_count> directory_locates{};
    std::optional<StockLocate> selected_locate{};
    Orderbook book{};

    std::ranges::sort(checkpoint_times);
    const auto duplicates{ std::ranges::unique(checkpoint_times) };
    checkpoint_times.erase(duplicates.begin(), duplicates.end());

    std::vector<BookCheckpoint> checkpoints;
    checkpoints.reserve(checkpoint_times.size());
    ItchTimestamp last_timestamp{};

    const auto record_checkpoints_before = [&](const ItchTimestamp timestamp) {
        while (checkpoints.size() < checkpoint_times.size() && checkpoint_times[checkpoints.size()] < timestamp) {
            checkpoints.push_back({ checkpoint_times[checkpoints.size()], book.best(Side::BID), book.best(Side::ASK) });
        }
    };

    itch::detail::for_each_frame(input, [&](const ByteBuffer payload) {
        const auto type{ payload.front() };

        if (!checkpoint_times.empty()) {
            const auto timestamp{ decode_timestamp(payload) };
            if (timestamp < last_timestamp) {
                throw std::runtime_error{ "ITCH timestamps must be in order for checkpoint replay" };
            }
            // Wait for a later timestamp so the snapshot includes every update at the cutoff.
            record_checkpoints_before(timestamp);
            last_timestamp = timestamp;
        }

        if (type == itch::system_event_type) {
            validate_system_event(payload);
            return;
        }

        if (type == itch::stock_directory_type) {
            const auto [locate, directory_symbol]{ decode_stock_directory(payload) };

            if (directory_symbol == symbol) {
                if (selected_locate != locate && (selected_locate || directory_locates.test(locate))) {
                    throw std::runtime_error{ "Conflicting ITCH Stock Directory entry for the selected symbol" };
                }

                selected_locate = locate;
            }
            else if (selected_locate == locate) {
                throw std::runtime_error{ "Conflicting ITCH Stock Directory entry for the selected symbol" };
            }

            directory_locates.set(locate);

            return;
        }

        if (!itch::detail::is_displayed_order_update(type)) {
            return;
        }

        const auto locate{ decode_stock_locate(payload) };

        if (!directory_locates.test(locate)) {
            throw std::runtime_error{ "ITCH message has no Stock Directory entry for its stock locate" };
        }

        if (selected_locate == locate) {
            itch::detail::apply_order_message(payload, book);
        }
    });

    if (!selected_locate) {
        throw std::runtime_error{ std::format("Symbol '{}' is absent from the Stock Directory", symbol) };
    }

    if (!checkpoint_times.empty()) {
        if (checkpoint_times.back() > last_timestamp) {
            throw std::runtime_error{ "A checkpoint is later than the final ITCH timestamp" };
        }
        record_checkpoints_before(last_timestamp + ItchTimestamp{ 1 });
    }

    return { std::move(book), std::move(checkpoints) };
}

inline Orderbook replay_symbol(std::istream& input, const std::string_view symbol)
{
    return replay_symbol(input, symbol, {}).book;
}

#endif // ITCH_REPLAY_ORDERBOOK_REPLAY_H
