#ifndef ITCH_REPLAY_ORDERBOOK_CLI_OPTIONS_H
#define ITCH_REPLAY_ORDERBOOK_CLI_OPTIONS_H

#include <iosfwd>
#include <optional>
#include <vector>

#include <itch/feed/binary_reader.h>
#include <itch/feed/itch_decoder.h>
#include <itch/orderbook/ladder_window.h>

namespace itch::cli {

enum class Mode
{
    REPLAY,
    SYMBOL_REPLAY,
    INSPECT
};

enum class BookImplementation
{
    MAP,
    SORTED_VECTOR,
    PRICE_LADDER,
    INDEXED_LADDER,
    DENSE_INDEXED_LADDER
};

struct ReplayOptions
{
    BookImplementation book{ BookImplementation::MAP };
    FrameReader reader{ FrameReader::BLOCK };
    std::vector<ItchTimestamp> checkpoint_times;
    std::optional<LadderWindow> ladder_window;
};

Mode select_mode(int argc, char* argv[]);
ReplayOptions parse_replay_options(int argc, char* argv[], int first_option, Mode mode);
void print_usage(std::ostream& output);

} // namespace itch::cli

#endif // ITCH_REPLAY_ORDERBOOK_CLI_OPTIONS_H
