#ifndef ITCH_REPLAY_ORDERBOOK_CLI_OUTPUT_H
#define ITCH_REPLAY_ORDERBOOK_CLI_OUTPUT_H

#include <span>
#include <string_view>

#include <itch/replay/inspect.h>
#include <itch/replay/replay.h>

namespace itch::cli {

void print_quotes(const BestQuote& bid, const BestQuote& ask);
void print_replay_diagnostics(const ReplayDiagnostics& diagnostics);
void print_message_counts(const MessageCounts& counts);
void print_symbol_replay(
    std::string_view symbol,
    std::span<const BookCheckpoint> checkpoints,
    const BestQuote& bid,
    const BestQuote& ask
);

template <typename Book>
void print_symbol_replay(const std::string_view symbol, const BookReplayResult<Book>& result)
{
    print_symbol_replay(symbol, result.checkpoints, result.book.best(Side::BID), result.book.best(Side::ASK));
}

} // namespace itch::cli

#endif // ITCH_REPLAY_ORDERBOOK_CLI_OUTPUT_H
