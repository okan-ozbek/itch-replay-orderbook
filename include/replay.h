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
#include "order_event.h"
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

template <typename Book>
struct BookReplayResult
{
    Book book;
    std::vector<BookCheckpoint> checkpoints;
};

using SymbolReplayResult = BookReplayResult<Orderbook>;

namespace itch::detail {

template <typename Book>
void apply_order_message(const ByteBuffer payload, Book& book)
{
    apply_order_event(decode_order_event(payload), book);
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

inline bool is_displayed_order_message(const std::byte type)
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

template <typename Apply, typename Observe>
void for_each_symbol_order_message(
    std::istream& input,
    const std::string_view symbol,
    Apply apply,
    Observe observe,
    const FrameReader reader = FrameReader::PER_FRAME
)
{
    constexpr std::size_t locate_count{ std::numeric_limits<StockLocate>::max() + std::size_t{ 1 } };

    std::bitset<locate_count> directory_locates{};
    std::optional<StockLocate> selected_locate{};

    for_each_frame(StreamFrameInput{ input, reader }, [&](const ByteBuffer payload) {
        observe(payload);

        const auto type{ payload.front() };

        if (type == system_event_type) {
            validate_system_event(payload);
            return;
        }

        if (type == stock_directory_type) {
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

        if (!is_displayed_order_message(type)) {
            return;
        }

        const auto locate{ decode_stock_locate(payload) };

        if (!directory_locates.test(locate)) {
            throw std::runtime_error{ "ITCH message has no Stock Directory entry for its stock locate" };
        }

        if (selected_locate == locate) {
            apply(payload);
        }
    });

    if (!selected_locate) {
        throw std::runtime_error{ std::format("Symbol '{}' is absent from the Stock Directory", symbol) };
    }
}

} // namespace itch::detail

inline void replay(const ByteBuffer bytes, Orderbook& book)
{
    itch::detail::replay_frames(bytes, [&](const ByteBuffer payload) {
        itch::detail::apply_order_message(payload, book);
    });
}

inline void replay(std::istream& input, Orderbook& book, const itch::FrameReader reader = itch::FrameReader::PER_FRAME)
{
    const itch::detail::StreamFrameInput frames{ input, reader };

    itch::detail::replay_frames(frames, [&](const ByteBuffer payload) {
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

template <typename Book = Orderbook>
BookReplayResult<Book> replay_symbol(
    std::istream& input,
    const std::string_view symbol,
    std::vector<ItchTimestamp> checkpoint_times,
    const itch::FrameReader reader = itch::FrameReader::PER_FRAME
)
{
    Book book{};
    const auto apply_message = [&](const ByteBuffer payload) {
        itch::detail::apply_order_message(payload, book);
    };

    if (checkpoint_times.empty()) {
        itch::detail::for_each_symbol_order_message(input, symbol, apply_message, [](ByteBuffer) {}, reader);
        return { std::move(book), {} };
    }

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

    const auto observe_timestamp = [&](const ByteBuffer payload) {
        const auto timestamp{ decode_timestamp(payload) };

        if (timestamp < last_timestamp) {
            throw std::runtime_error{ "ITCH timestamps must be in order for checkpoint replay" };
        }

        // Wait for a later timestamp so the snapshot includes every update at the cutoff.
        record_checkpoints_before(timestamp);
        last_timestamp = timestamp;
    };

    itch::detail::for_each_symbol_order_message(
        input,
        symbol,
        apply_message,
        observe_timestamp,
        reader
    );

    if (checkpoint_times.back() > last_timestamp) {
        throw std::runtime_error{ "A checkpoint is later than the final ITCH timestamp" };
    }
    record_checkpoints_before(last_timestamp + ItchTimestamp{ 1 });

    return { std::move(book), std::move(checkpoints) };
}

template <typename Book = Orderbook>
Book replay_symbol(std::istream& input, const std::string_view symbol)
{
    return replay_symbol<Book>(input, symbol, {}).book;
}

inline std::vector<itch::OrderEvent> load_symbol_order_events(
    std::istream& input,
    const std::string_view symbol
)
{
    std::vector<itch::OrderEvent> events;

    itch::detail::for_each_symbol_order_message(
        input,
        symbol,
        [&](const ByteBuffer payload) {
            events.push_back(itch::decode_order_event(payload));
        },
        [](ByteBuffer) {}
    );

    return events;
}

#endif // ITCH_REPLAY_ORDERBOOK_REPLAY_H
