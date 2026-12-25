#ifndef ITCH_REPLAY_ORDERBOOK_CLI_OPTIONS_H
#define ITCH_REPLAY_ORDERBOOK_CLI_OPTIONS_H

#include <iosfwd>
#include <optional>
#include <vector>

#include <itch/feed/binary_reader.h>
#include <itch/feed/itch_decoder.h>
#include <itch/feed/mold_udp64.h>
#include <itch/orderbook/ladder_window.h>

namespace itch::cli {

enum class Mode
{
    REPLAY,
    SYMBOL_REPLAY,
    INSPECT,
    ALL_SYMBOLS,
    MOLD_SEND,
    MOLD_RECEIVE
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

struct MulticastOptions
{
    MulticastEndpoint endpoint;
    std::optional<MoldUdp64Session> session;
    std::chrono::milliseconds timeout{ std::chrono::seconds{ 10 } };
    std::chrono::microseconds packet_delay{};
    std::optional<std::uint16_t> request_port;
    std::optional<MoldUdp64RequestServer> request_server;
    std::size_t drop_packet{};
    int receive_buffer_bytes{ 4 * 1024 * 1024 };
    unsigned packets_per_second{};
    unsigned reply_packets{ 1 };
    std::size_t request_window{ 1 };
    bool multi_reply{};
    bool live{};
    unsigned burst_packets{ 1 };
    std::chrono::milliseconds heartbeat_interval{ std::chrono::seconds{ 1 } };
    std::optional<MulticastEndpoint> backup;
};

Mode select_mode(int argc, char* argv[]);
ReplayOptions parse_replay_options(int argc, char* argv[], int first_option, Mode mode);
MulticastOptions parse_multicast_options(int argc, char* argv[], int first_option, Mode mode);
void print_usage(std::ostream& output);

} // namespace itch::cli

#endif // ITCH_REPLAY_ORDERBOOK_CLI_OPTIONS_H
