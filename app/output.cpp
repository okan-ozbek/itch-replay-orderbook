#include "output.h"

#include <chrono>
#include <cstddef>
#include <format>
#include <iostream>
#include <numeric>
#include <string>

namespace itch::cli {

namespace {

void print_quote(const std::string_view label, const BestQuote& quote, const bool decimal_prices = false)
{
    if (!quote) {
        std::cout << std::format("{}: empty\n", label);

        return;
    }

    const auto price{ quote->price.units };
    const auto quantity{ quote->quantity };
    constexpr std::uint32_t price_scale{ 10000 };
    const auto price_text{ decimal_prices
        ? std::format("${}.{:04}", price / price_scale, price % price_scale)
        : std::to_string(price) };

    std::cout << std::format("{}: {} {} at {}\n", label, quantity, quantity == 1 ? "share" : "shares", price_text);
}

void print_checkpoint(const BookCheckpoint& checkpoint)
{
    const std::chrono::hh_mm_ss time{ std::chrono::floor<std::chrono::seconds>(checkpoint.time) };

    std::cout << std::format(
        "Checkpoint {:02}:{:02}:{:02} ET\n", time.hours().count(), time.minutes().count(), time.seconds().count()
    );

    print_quote("BID", checkpoint.bid, true);
    print_quote("ASK", checkpoint.ask, true);
}

} // namespace

void print_quotes(const BestQuote& bid, const BestQuote& ask)
{
    print_quote("BID", bid);
    print_quote("ASK", ask);
}

void print_replay_diagnostics(const ReplayDiagnostics& diagnostics)
{
    std::cerr << std::format(
        "Unknown order references: {}\n{}\nITCH End of Messages seen: {}\n",
        diagnostics.unknown_order_references ? std::to_string(*diagnostics.unknown_order_references) : "unavailable",
        diagnostics.mold_end_of_session_seen ? "MoldUDP64 End of Session seen: yes"
            : diagnostics.session_end_marker_seen ? "BinaryFILE session end marker seen: yes"
            : "BinaryFILE session end marker seen: no",
        diagnostics.itch_end_of_messages_seen ? "yes" : "no"
    );
    if (diagnostics.mold_recovery.requests_sent != 0) {
        std::cerr << std::format(
            "MoldUDP64 recovery requests: {}\nMoldUDP64 messages recovered: {}\n",
            diagnostics.mold_recovery.requests_sent, diagnostics.mold_recovery.messages_recovered
        );
    }
}

void print_symbol_replay(
    const std::string_view symbol,
    const std::span<const BookCheckpoint> checkpoints,
    const BestQuote& bid,
    const BestQuote& ask
)
{
    std::cout << std::format("Symbol: {}\n", symbol);

    for (const auto& checkpoint : checkpoints) {
        print_checkpoint(checkpoint);
    }

    if (!checkpoints.empty()) {
        std::cout << "Final quote\n";
    }

    print_quotes(bid, ask);
}

void print_message_counts(const MessageCounts& counts)
{
    const auto total{ std::accumulate(counts.begin(), counts.end(), std::size_t{}) };
    std::cout << std::format("Messages: {}\n", total);

    for (std::size_t type{}; type < counts.size(); ++type) {
        constexpr std::size_t last_visible_ascii{ 0x7E };
        const auto count{ counts[type] };

        if (count == 0) {
            continue;
        }

        if (constexpr std::size_t first_visible_ascii{ 0x21 }; type >= first_visible_ascii && type <= last_visible_ascii) {
            std::cout << std::format("{}: {}\n", static_cast<char>(type), count);
        } else {
            std::cout << std::format("0x{:02X}: {}\n", type, count);
        }
    }
}

} // namespace itch::cli
