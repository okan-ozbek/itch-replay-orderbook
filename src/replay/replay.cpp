#include "../../include/replay.h"

namespace itch::detail {

[[noreturn]] void throw_unsupported_order_message(const std::byte type)
{
    throw std::runtime_error{
        std::format("Unsupported ITCH message type in replay (0x{:02X})", std::to_integer<unsigned int>(type))
    };
}

} // namespace itch::detail

namespace {

template <typename Input, typename Apply>
void replay_frames(Input& input, Apply apply)
{
    itch::detail::for_each_frame(input, [&](const ByteBuffer payload) {
        if (payload.front() == itch::system_event_type) {
            validate_system_event(payload);
        } else {
            apply(payload);
        }
    });
}

} // namespace

void replay(const ByteBuffer bytes, Orderbook& book)
{
    replay_frames(bytes, [&](const ByteBuffer payload) {
        itch::detail::apply_order_message(payload, book);
    });
}

void replay(std::istream& input, Orderbook& book, const itch::FrameReader reader)
{
    const itch::detail::StreamFrameInput frames{ input, reader };

    replay_frames(frames, [&](const ByteBuffer payload) {
        itch::detail::apply_order_message(payload, book);
    });
}

void replay(const ByteBuffer bytes, SymbolOrderbooks& books)
{
    replay_frames(bytes, [&](const ByteBuffer payload) {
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

std::vector<itch::OrderEvent> load_symbol_order_events(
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
