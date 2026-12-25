#include <itch/replay/replay.h>

#include <array>
#include <exception>
#include <thread>

#include "spsc_queue.h"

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

namespace {

template <typename Input>
void replay_books(Input& input, SymbolOrderbooks& books, ReplayDiagnostics* diagnostics)
{
    const auto total_unknown_references = [&books] {
        std::size_t total{};
        for (const auto& entry : books) {
            total += entry.second.book.unknown_order_references();
        }
        return total;
    };
    const auto before{ diagnostics ? total_unknown_references() : 0 };
    auto observed{ replay_messages(frame_source(input), [&](const ByteBuffer payload) {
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

        if (!detail::is_displayed_order_message(payload.front())) {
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

} // namespace

void replay(const ByteBuffer bytes, SymbolOrderbooks& books, ReplayDiagnostics* diagnostics)
{
    replay_books(bytes, books, diagnostics);
}

void replay(std::istream& input, SymbolOrderbooks& books, const FrameReader reader, ReplayDiagnostics* diagnostics)
{
    const detail::StreamFrameInput frames{ input, reader };
    replay_books(frames, books, diagnostics);
}

Orderbook replay_mold_udp64(
    MoldUdp64Receiver& receiver,
    const std::optional<std::string_view> symbol,
    const std::optional<MoldUdp64Session> session,
    ReplayDiagnostics* diagnostics,
    const std::function<void(MoldUdp64BookStatus)>& observe_status
)
{
    Orderbook book;
    const auto read = [&](auto visit, ReplayDiagnostics& observed) {
        observed.mold_recovery = receiver.receive([&](const ByteBuffer payload) {
            if (payload.empty()) {
                throw std::runtime_error{ "Empty ITCH message in MoldUDP64 packet" };
            }
            visit(payload);
        }, session, observe_status);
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

Orderbook replay_mold_udp64_live(
    MoldUdp64Receiver& receiver, const std::optional<std::string_view> symbol,
    const std::optional<MoldUdp64Session> session, const LiveReplayObservers& observers,
    ReplayDiagnostics* diagnostics
)
{
    using Clock = std::chrono::steady_clock;
    struct Message
    {
        std::array<std::byte, 128> small{};
        std::vector<std::byte> large;
        std::size_t size{};
        Clock::time_point received{};

        Message() = default;
        Message(const ByteBuffer bytes, const Clock::time_point time)
            : size{ bytes.size() }, received{ time }
        {
            if (size <= small.size()) {
                std::ranges::copy(bytes, small.begin());
            } else {
                large.assign(bytes.begin(), bytes.end());
            }
        }

        [[nodiscard]] ByteBuffer payload() const
        {
            return size <= small.size() ? ByteBuffer{ small }.first(size) : ByteBuffer{ large };
        }
    };
    struct Event
    {
        std::optional<MoldUdp64BookStatus> status;
        Message message;

        Event() = default;
        explicit Event(const MoldUdp64BookStatus update) : status{ update } {}
        Event(const ByteBuffer bytes, const Clock::time_point time) : message{ bytes, time } {}
    };
    auto queue{ std::make_unique<detail::SpscQueue<Event, 1024>>() };
    Orderbook book;
    ReplayDiagnostics observed;
    std::exception_ptr consumer_failure;
    std::jthread consumer{ [&] {
        try {
            bool stale{};
            Clock::time_point received{};
            BestQuote last_bid;
            BestQuote last_ask;
            const auto publish = [&](const bool recovered) {
                if (!observers.quote || stale) {
                    return;
                }
                const auto bid{ book.best(Side::BID) };
                const auto ask{ book.best(Side::ASK) };
                if (recovered || bid != last_bid || ask != last_ask) {
                    last_bid = bid;
                    last_ask = ask;
                    observers.quote({ bid, ask, std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - received),
                                      recovered });
                }
            };
            const auto read = [&](auto visit, ReplayDiagnostics&) {
                while (auto event = queue->pop()) {
                    if (const auto& status = event->status) {
                        stale = status->state != MoldUdp64BookState::RECOVERED;
                        if (observers.status) {
                            observers.status(*status);
                        }
                        if (!stale) {
                            received = status->received_at;
                            publish(true);
                        }
                    } else {
                        const auto& message{ event->message };
                        if (message.size == 0) {
                            throw std::runtime_error{ "Empty ITCH message in MoldUDP64 packet" };
                        }
                        received = message.received;
                        visit(message.payload());
                    }
                }
            };
            const auto apply = [&](const ByteBuffer payload) {
                detail::apply_order_message(payload, book);
                publish(false);
            };
            observed = symbol
                ? detail::for_each_symbol_order_message_from(read, *symbol, apply, [](ByteBuffer) {})
                : replay_messages(read, apply);
        } catch (...) {
            consumer_failure = std::current_exception();
            queue->close();
        }
    } };

    std::exception_ptr producer_failure;
    MoldUdp64RecoveryStats recovery;
    bool terminal_status{};
    struct ConsumerStopped {};
    const auto push = [&](Event event) {
        if (!queue->push(std::move(event))) {
            throw ConsumerStopped{};
        }
    };
    try {
        recovery = receiver.receive_timed(
            [&](const ByteBuffer bytes, const Clock::time_point received) {
                push(Event{ bytes, received });
            },
            session,
            [&](const MoldUdp64BookStatus status) {
                terminal_status = status.state == MoldUdp64BookState::UNRECOVERABLE;
                push(Event{ status });
            }
        );
    } catch (const ConsumerStopped&) {
        // The consumer closed the queue and will report its error after join().
    } catch (...) {
        producer_failure = std::current_exception();
        if (!terminal_status) {
            queue->push(Event{ MoldUdp64BookStatus{ MoldUdp64BookState::UNRECOVERABLE, 0, 0 } });
        }
    }
    queue->close();
    consumer.join();
    if (producer_failure) {
        std::rethrow_exception(producer_failure);
    }
    if (consumer_failure) {
        std::rethrow_exception(consumer_failure);
    }
    if (diagnostics) {
        observed.mold_recovery = recovery;
        observed.mold_end_of_session_seen = true;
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
