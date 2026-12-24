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

template <typename Input, typename Apply>
ReplayDiagnostics replay_frames(Input& input, Apply apply)
{
    ReplayDiagnostics diagnostics;
    const auto visit = [&](const ByteBuffer payload) {
        if (payload.front() == system_event_type) {
            detail::observe_system_event(payload, diagnostics);
        } else {
            apply(payload);
        }
    };
    diagnostics.session_end_marker_seen = detail::for_each_frame(input, visit) == detail::FrameTermination::SESSION_END_MARKER;
    return diagnostics;
}

template <typename Input>
void replay_book(Input& input, Orderbook& book, ReplayDiagnostics* diagnostics)
{
    const auto before{ book.unknown_order_references() };
    auto observed{ replay_frames(input, [&](const ByteBuffer payload) {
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
    auto observed{ replay_frames(bytes, [&](const ByteBuffer payload) {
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
