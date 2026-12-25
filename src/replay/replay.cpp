#include <itch/replay/replay.h>

namespace itch {

namespace detail {

[[noreturn]]
void throw_unsupported_order_message(const std::byte type)
{
    throw std::runtime_error{
        std::format("Unsupported ITCH message type in replay (0x{:02X})", std::to_integer<unsigned int>(type))
    };
}

} // namespace detail

namespace {

template <typename Read, typename Apply>
ReplayDiagnostics replay_messages(Read read, Apply apply)
{
    ReplayDiagnostics diagnostics;
    read([&](const ByteBuffer payload) {
        if (payload.front() == system_event_type) {
            detail::observe_system_event(payload, diagnostics);
        } else {
            apply(payload);
        }
    }, diagnostics);
    return diagnostics;
}

template <typename Input>
auto frame_source(Input& input)
{
    return [&](auto visit, ReplayDiagnostics& diagnostics) {
        diagnostics.session_end_marker_seen =
            detail::for_each_frame(input, visit) == detail::FrameTermination::SESSION_END_MARKER;
    };
}

template <typename Input>
void replay_book(Input& input, Orderbook& book, ReplayDiagnostics* diagnostics)
{
    const auto before{ book.unknown_order_references() };
    auto observed{ replay_messages(frame_source(input), [&](const ByteBuffer payload) {
        detail::apply_order_message(payload, book);
    }) };

    if (diagnostics) {
        observed.unknown_order_references = book.unknown_order_references() - before;
        *diagnostics = observed;
    }
}

} // namespace

void replay(const ByteBuffer bytes, Orderbook& book, ReplayDiagnostics* diagnostics)
{
    replay_book(bytes, book, diagnostics);
}

void replay(std::istream& input, Orderbook& book, const FrameReader reader, ReplayDiagnostics* diagnostics)
{
    const detail::StreamFrameInput frames{ input, reader };
    replay_book(frames, book, diagnostics);
}

void replay(const ByteBuffer bytes, SymbolOrderbooks& books, ReplayDiagnostics* diagnostics)
{
    const auto total_unknown_references = [&books] {
        std::size_t total{};
        for (const auto& entry : books) {
            total += entry.second.book.unknown_order_references();
        }
        return total;
    };
    const auto before{ diagnostics ? total_unknown_references() : 0 };
    auto observed{ replay_messages(frame_source(bytes), [&](const ByteBuffer payload) {
        if (payload.front() == stock_directory_type) {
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

        detail::apply_order_message(payload, entry->second.book);
    }) };

    if (diagnostics) {
        observed.unknown_order_references = total_unknown_references() - before;
        *diagnostics = observed;
    }
}

Orderbook replay_mold_udp64(
    MoldUdp64Receiver& receiver,
    const std::optional<std::string_view> symbol,
    const std::optional<MoldUdp64Session> session,
    ReplayDiagnostics* diagnostics
)
{
    Orderbook book;
    const auto read = [&](auto visit, ReplayDiagnostics& observed) {
        observed.mold_recovery = receiver.receive([&](const ByteBuffer payload) {
            if (payload.empty()) {
                throw std::runtime_error{ "Empty ITCH message in MoldUDP64 packet" };
            }
            visit(payload);
        }, session);
        observed.mold_end_of_session_seen = true;
    };
    const auto apply = [&](const ByteBuffer payload) { detail::apply_order_message(payload, book); };
    auto observed{ symbol
        ? detail::for_each_symbol_order_message_from(read, *symbol, apply, [](ByteBuffer) {})
        : replay_messages(read, apply) };

    if (diagnostics) {
        observed.unknown_order_references = book.unknown_order_references();
        *diagnostics = observed;
    }
    return book;
}

std::vector<OrderEvent> load_symbol_order_events(
    std::istream& input,
    const std::string_view symbol
)
{
    std::vector<OrderEvent> events;

    detail::for_each_symbol_order_message(
        input,
        symbol,
        [&](const ByteBuffer payload) {
            events.push_back(decode_order_event(payload));
        },
        [](ByteBuffer) {}
    );

    return events;
}

} // namespace itch
