#ifndef ITCH_REPLAY_ORDERBOOK_REPLAY_H
#define ITCH_REPLAY_ORDERBOOK_REPLAY_H

#include <algorithm>
#include <bitset>
#include <concepts>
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

#include <itch/feed/binary_reader.h>
#include <itch/feed/decode_order_event.h>
#include <itch/feed/itch_decoder.h>
#include <itch/feed/mold_udp64.h>
#include <itch/orderbook/apply_order_event.h>
#include <itch/orderbook/indexed_orderbook.h>
#include <itch/orderbook/order_event.h>
#include <itch/orderbook/orderbook.h>

namespace itch {

struct SymbolOrderbook
{
    std::string symbol;
    Orderbook book;
};

using SymbolOrderbooks = std::unordered_map<StockLocate, SymbolOrderbook>;

struct ReplayDiagnostics
{
    // Custom replay books can omit the count.
    std::optional<std::size_t> unknown_order_references;
    bool session_end_marker_seen{};
    bool itch_end_of_messages_seen{};
    bool mold_end_of_session_seen{};
    MoldUdp64RecoveryStats mold_recovery{};
};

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

template <typename Book>
concept StreamingReplayBook = OrderEventBook<Book> && std::default_initializable<Book> && std::move_constructible<Book>
    && requires (Book& book) {
        { book.best(Side::BID) } -> std::convertible_to<BestQuote>;
    };

namespace detail {

template <typename Book>
std::optional<std::size_t> count_unknown_references(const Book& book, const std::size_t before = 0)
{
    if constexpr (requires { { book.unknown_order_references() } -> std::same_as<std::size_t>; }) {
        return book.unknown_order_references() - before;
    }
    return std::nullopt;
}

inline void observe_system_event(const ByteBuffer payload, ReplayDiagnostics& diagnostics)
{
    validate_system_event(payload);
    if (payload.back() == std::byte{ 'C' }) {
        diagnostics.itch_end_of_messages_seen = true;
    }
}

template <OrderEventBook Book>
void apply_order_message(const ByteBuffer payload, Book& book)
{
    apply_order_event(decode_order_event(payload), book);
}

[[noreturn]]
void throw_unsupported_order_message(std::byte type);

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
        throw_unsupported_order_message(type);
    }
}

template <typename Read, typename Apply, typename Observe>
ReplayDiagnostics for_each_symbol_order_message_from(
    Read read,
    const std::string_view symbol,
    Apply apply,
    Observe observe
)
{
    constexpr std::size_t locate_count{ std::numeric_limits<StockLocate>::max() + std::size_t{ 1 } };

    std::bitset<locate_count> directory_locates{};
    std::optional<StockLocate> selected_locate{};
    ReplayDiagnostics diagnostics;

    read([&](const ByteBuffer payload) {
        observe(payload);

        const auto type{ payload.front() };

        if (type == system_event_type) {
            observe_system_event(payload, diagnostics);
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
    }, diagnostics);

    if (!selected_locate) {
        throw std::runtime_error{ std::format("Symbol '{}' is absent from the Stock Directory", symbol) };
    }

    return diagnostics;
}

template <typename Apply, typename Observe>
ReplayDiagnostics for_each_symbol_order_message(
    std::istream& input,
    const std::string_view symbol,
    Apply apply,
    Observe observe,
    const FrameReader reader = FrameReader::PER_FRAME
)
{
    return for_each_symbol_order_message_from([&](auto visit, ReplayDiagnostics& diagnostics) {
        diagnostics.session_end_marker_seen =
            for_each_frame(StreamFrameInput{ input, reader }, visit) == FrameTermination::SESSION_END_MARKER;
    }, symbol, apply, observe);
}

template <typename Apply, typename Record>
ReplayDiagnostics for_each_symbol_order_message_with_checkpoints(
    std::istream& input,
    const std::string_view symbol,
    std::vector<ItchTimestamp> checkpoint_times,
    Apply apply,
    Record record,
    const FrameReader reader
)
{
    if (checkpoint_times.empty()) {
        return for_each_symbol_order_message(input, symbol, apply, [](ByteBuffer) {}, reader);
    }

    std::ranges::sort(checkpoint_times);
    const auto duplicates{ std::ranges::unique(checkpoint_times) };
    checkpoint_times.erase(duplicates.begin(), duplicates.end());

    auto next_checkpoint{ checkpoint_times.begin() };
    ItchTimestamp last_timestamp{};
    const auto observe_timestamp = [&](const ByteBuffer payload) {
        const auto timestamp{ decode_timestamp(payload) };

        if (timestamp < last_timestamp) {
            throw std::runtime_error{ "ITCH timestamps must be in order for checkpoint replay" };
        }

        // Wait for a later timestamp so the snapshot includes every update at the cutoff.
        while (next_checkpoint != checkpoint_times.end() && *next_checkpoint < timestamp) {
            record(*next_checkpoint++);
        }
        last_timestamp = timestamp;
    };

    const auto diagnostics{ for_each_symbol_order_message(input, symbol, apply, observe_timestamp, reader) };

    if (checkpoint_times.back() > last_timestamp) {
        throw std::runtime_error{ "A checkpoint is later than the final ITCH timestamp" };
    }

    for (; next_checkpoint != checkpoint_times.end(); ++next_checkpoint) {
        record(*next_checkpoint);
    }

    return diagnostics;
}

} // namespace detail

void replay(ByteBuffer bytes, Orderbook& book, ReplayDiagnostics* diagnostics = nullptr);

void replay(
    std::istream& input,
    Orderbook& book,
    FrameReader reader = FrameReader::PER_FRAME,
    ReplayDiagnostics* diagnostics = nullptr
);

void replay(ByteBuffer bytes, SymbolOrderbooks& books, ReplayDiagnostics* diagnostics = nullptr);
void replay(
    std::istream& input, SymbolOrderbooks& books, FrameReader reader = FrameReader::PER_FRAME,
    ReplayDiagnostics* diagnostics = nullptr
);

Orderbook replay_mold_udp64(
    MoldUdp64Receiver& receiver,
    std::optional<std::string_view> symbol = std::nullopt,
    std::optional<MoldUdp64Session> session = std::nullopt,
    ReplayDiagnostics* diagnostics = nullptr,
    const std::function<void(MoldUdp64BookStatus)>& observe_status = {}
);

struct LiveQuote
{
    BestQuote bid;
    BestQuote ask;
    std::chrono::nanoseconds packet_to_quote;
    bool after_recovery{};
};

struct LiveReplayObservers
{
    std::function<void(MoldUdp64BookStatus)> status;
    std::function<void(const LiveQuote&)> quote;
};

// Both observer callbacks run on the consumer thread. A producer failure is rethrown after the queue drains.
Orderbook replay_mold_udp64_live(
    MoldUdp64Receiver& receiver,
    std::optional<std::string_view> symbol,
    std::optional<MoldUdp64Session> session,
    const LiveReplayObservers& observers,
    ReplayDiagnostics* diagnostics = nullptr
);

template <StreamingReplayBook Book = Orderbook>
BookReplayResult<Book> replay_symbol(
    std::istream& input,
    const std::string_view symbol,
    std::vector<ItchTimestamp> checkpoint_times,
    const FrameReader reader = FrameReader::PER_FRAME,
    Book book = Book{},
    ReplayDiagnostics* diagnostics = nullptr
)
{
    std::vector<BookCheckpoint> checkpoints;
    checkpoints.reserve(checkpoint_times.size());
    const auto before{ diagnostics ? detail::count_unknown_references(book).value_or(0) : 0 };

    auto observed{ detail::for_each_symbol_order_message_with_checkpoints(
        input,
        symbol,
        std::move(checkpoint_times),
        [&](const ByteBuffer payload) { detail::apply_order_message(payload, book); },
        [&](const ItchTimestamp time) {
            checkpoints.push_back({ time, book.best(Side::BID), book.best(Side::ASK) });
        },
        reader
    ) };

    if (diagnostics) {
        observed.unknown_order_references = detail::count_unknown_references(book, before);
        *diagnostics = observed;
    }

    return { std::move(book), std::move(checkpoints) };
}

template <StreamingReplayBook Book = Orderbook>
Book replay_symbol(std::istream& input, const std::string_view symbol)
{
    return replay_symbol<Book>(input, symbol, {}).book;
}

// Buffers the selected updates and remaps order references before building the book.
// Keeping this entry point inline preserves the dense scan's throughput in Release builds.
inline BookReplayResult<DenseIndexedLadderOrderbook> replay_dense_symbol(
    std::istream& input,
    const std::string_view symbol,
    std::vector<ItchTimestamp> checkpoint_times,
    const FrameReader reader = FrameReader::PER_FRAME,
    const LadderWindow window = {},
    ReplayDiagnostics* diagnostics = nullptr
)
{
    std::vector<OrderEvent> events;
    std::vector<std::pair<ItchTimestamp, std::size_t>> checkpoint_offsets;
    checkpoint_offsets.reserve(checkpoint_times.size());

    auto observed{ detail::for_each_symbol_order_message_with_checkpoints(
        input,
        symbol,
        std::move(checkpoint_times),
        [&](const ByteBuffer payload) { events.push_back(decode_order_event(payload)); },
        [&](const ItchTimestamp time) { checkpoint_offsets.emplace_back(time, events.size()); },
        reader
    ) };

    DenseIndexedLadderOrderbook book{ remap_order_references(events), window };
    std::vector<BookCheckpoint> checkpoints;
    checkpoints.reserve(checkpoint_offsets.size());
    std::size_t next_event{};

    const auto apply_until = [&](const std::size_t end) {
        for (; next_event < end; ++next_event) {
            apply_order_event(events[next_event], book);
        }
    };

    for (const auto& [time, end] : checkpoint_offsets) {
        apply_until(end);
        checkpoints.push_back({ time, book.best(Side::BID), book.best(Side::ASK) });
    }
    apply_until(events.size());

    if (diagnostics) {
        observed.unknown_order_references = book.unknown_order_references();
        *diagnostics = observed;
    }

    return { std::move(book), std::move(checkpoints) };
}

std::vector<OrderEvent> load_symbol_order_events(
    std::istream& input,
    std::string_view symbol
);

} // namespace itch

#endif // ITCH_REPLAY_ORDERBOOK_REPLAY_H
