#include "cli_options.h"

#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <format>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace itch::cli {

namespace {

struct BookChoice
{
    std::string_view name;
    BookImplementation implementation;
};

constexpr std::array book_choices{
    BookChoice{ "map", BookImplementation::MAP },
    BookChoice{ "sorted-vector", BookImplementation::SORTED_VECTOR },
    BookChoice{ "price-ladder", BookImplementation::PRICE_LADDER },
    BookChoice{ "indexed-ladder", BookImplementation::INDEXED_LADDER },
    BookChoice{ "indexed-ladder-dense", BookImplementation::DENSE_INDEXED_LADDER }
};

std::string book_names(const std::string_view separator, const std::string_view last_separator)
{
    std::string names{ book_choices.front().name };
    for (std::size_t index{ 1 }; index < book_choices.size(); ++index) {
        names += index + 1 == book_choices.size() ? last_separator : separator;
        names += book_choices[index].name;
    }
    return names;
}

ItchTimestamp parse_checkpoint_time(const std::string_view time)
{
    const bool with_seconds{ time.size() == 8 };

    if ((!with_seconds && time.size() != 5) || time[2] != ':' || (with_seconds && time[5] != ':')) {
        throw std::runtime_error{ std::format("Invalid checkpoint time '{}'. Use HH:MM or HH:MM:SS", time) };
    }

    const auto read_component = [&](const std::size_t offset, const unsigned int limit) {
        const auto first{ time.data() + offset };
        const auto last{ first + 2 };
        unsigned int value{};

        if (const auto [end, error]{ std::from_chars(first, last, value) }; error != std::errc{} || end != last || value >= limit) {
            throw std::runtime_error{ std::format("Invalid checkpoint time '{}'. Use HH:MM or HH:MM:SS", time) };
        }

        return value;
    };

    const std::chrono::hours hours{ read_component(0, 24) };
    const std::chrono::minutes minutes{ read_component(3, 60) };
    const std::chrono::seconds seconds{
        with_seconds
            ? read_component(6, 60)
            : 0U
    };

    return hours + minutes + seconds;
}

FrameReader parse_frame_reader(const std::string_view reader)
{
    if (reader == "block") {
        return FrameReader::BLOCK;
    }

    if (reader == "per-frame") {
        return FrameReader::PER_FRAME;
    }

    if (reader == "read-ahead") {
        return FrameReader::READ_AHEAD;
    }

    throw std::runtime_error{ std::format("Unknown reader '{}'. Use block, per-frame, or read-ahead", reader) };
}

BookImplementation parse_book_implementation(const std::string_view book)
{
    for (const auto& choice : book_choices) {
        if (choice.name == book) {
            return choice.implementation;
        }
    }

    throw std::runtime_error{
        std::format("Unknown book '{}'. Use {}", book, book_names(", ", ", or "))
    };
}

int parse_integer(const std::string_view text, const std::string_view name, const int minimum, const int maximum)
{
    int number{};
    const auto last{ text.data() + text.size() };
    const auto [end, error]{ std::from_chars(text.data(), last, number) };
    if (error != std::errc{} || end != last || number < minimum || number > maximum) {
        throw std::invalid_argument{ std::format("{} must be an integer from {} to {}", name, minimum, maximum) };
    }
    return number;
}

} // namespace

Mode select_mode(const int argc, char* argv[])
{
    if (argc > 1 && std::string_view{ argv[1] } == "--inspect") {
        return Mode::INSPECT;
    }
    if (argc > 1 && std::string_view{ argv[1] } == "--all-symbols") {
        return Mode::ALL_SYMBOLS;
    }
    if (argc > 1 && std::string_view{ argv[1] } == "--mold-send") {
        return Mode::MOLD_SEND;
    }
    if (argc > 1 && std::string_view{ argv[1] } == "--mold-receive") {
        return Mode::MOLD_RECEIVE;
    }
    if (argc > 2 && !std::string_view{ argv[2] }.starts_with("--")) {
        return Mode::SYMBOL_REPLAY;
    }
    return Mode::REPLAY;
}

ReplayOptions parse_replay_options(const int argc, char* argv[], const int first_option, const Mode mode)
{
    ReplayOptions options;

    for (int index{ first_option }; index < argc; index += 2) {
        const std::string_view option{ argv[index] };

        if (option == "--reader") {
            if (index + 1 == argc) {
                throw std::runtime_error{ "--reader requires block, per-frame, or read-ahead" };
            }

            options.reader = parse_frame_reader(argv[index + 1]);

            continue;
        }

        if (mode != Mode::SYMBOL_REPLAY && (option == "--at" || option == "--book" || option == "--ladder-base-cents")) {
            throw std::runtime_error{ std::format("{} requires a replay symbol", option) };
        }

        if (option == "--ladder-base-cents") {
            if (index + 1 == argc) {
                throw std::runtime_error{ "--ladder-base-cents requires a price in whole cents" };
            }

            options.ladder_window = parse_ladder_base_cents(argv[index + 1]);

            continue;
        }

        if (option == "--at") {
            if (index + 1 == argc) {
                throw std::runtime_error{ "--at requires a time in HH:MM or HH:MM:SS format" };
            }

            options.checkpoint_times.push_back(parse_checkpoint_time(argv[index + 1]));

            continue;
        }

        if (option != "--book") {
            throw std::runtime_error{ std::format("Unknown replay option '{}'", option) };
        }

        if (index + 1 == argc) {
            throw std::runtime_error{ std::format("--book requires {}", book_names(", ", ", or ")) };
        }

        options.book = parse_book_implementation(argv[index + 1]);
    }

    if (options.ladder_window && (options.book == BookImplementation::MAP || options.book == BookImplementation::SORTED_VECTOR)) {
        throw std::runtime_error{ "--ladder-base-cents requires a ladder book" };
    }

    return options;
}

MulticastOptions parse_multicast_options(const int argc, char* argv[], const int first_option, const Mode mode)
{
    const bool sending{ mode == Mode::MOLD_SEND };
    const int group_index{ sending ? 3 : 2 };
    const auto port{ parse_integer(argv[group_index + 1], "UDP port", 1, std::numeric_limits<std::uint16_t>::max()) };
    MulticastOptions options;
    options.endpoint.group = argv[group_index];
    options.endpoint.port = static_cast<std::uint16_t>(port);
    MulticastEndpoint backup;

    for (int index{ first_option }; index < argc;) {
        const std::string_view option{ argv[index++] };
        if (!sending && option == "--multi-reply") {
            options.multi_reply = true;
            continue;
        }
        if (!sending && option == "--live") {
            options.live = true;
            continue;
        }
        if (index == argc || std::string_view{ argv[index] }.starts_with("--")) {
            throw std::invalid_argument{ std::format("{} requires a value", option) };
        }
        const std::string_view value{ argv[index++] };

        if (option == "--interface") {
            options.endpoint.interface_address = value;
        } else if (option == "--session") {
            options.session = make_mold_udp64_session(value);
        } else if (sending && option == "--delay-us") {
            options.packet_delay = std::chrono::microseconds{
                parse_integer(value, option, 0, std::numeric_limits<int>::max())
            };
        } else if (sending && option == "--request-port") {
            options.request_port = static_cast<std::uint16_t>(
                parse_integer(value, option, 1, std::numeric_limits<std::uint16_t>::max())
            );
        } else if (sending && option == "--drop-packet") {
            options.drop_packet = static_cast<std::size_t>(parse_integer(value, option, 1, std::numeric_limits<int>::max()));
        } else if (sending && option == "--packets-per-second") {
            options.packets_per_second = static_cast<unsigned>(parse_integer(value, option, 1, std::numeric_limits<int>::max()));
        } else if (sending && option == "--reply-packets") {
            options.reply_packets = static_cast<unsigned>(parse_integer(value, option, 1, 16));
        } else if (sending && option == "--burst-packets") {
            options.burst_packets = static_cast<unsigned>(parse_integer(value, option, 1, std::numeric_limits<int>::max()));
        } else if (sending && option == "--heartbeat-ms") {
            options.heartbeat_interval = std::chrono::milliseconds{ parse_integer(value, option, 0, std::numeric_limits<int>::max()) };
        } else if (!sending && option == "--backup-group") {
            backup.group = value;
        } else if (!sending && option == "--backup-port") {
            backup.port = static_cast<std::uint16_t>(parse_integer(value, option, 1, std::numeric_limits<std::uint16_t>::max()));
        } else if (!sending && option == "--backup-interface") {
            backup.interface_address = value;
        } else if (!sending && option == "--receive-buffer") {
            options.receive_buffer_bytes = parse_integer(value, option, 1, std::numeric_limits<int>::max());
        } else if (!sending && option == "--request-window") {
            options.request_window = static_cast<std::size_t>(
                parse_integer(value, option, 1, static_cast<int>(MoldUdp64RecoveryOptions::max_request_window))
            );
        } else if (!sending && option == "--request-server") {
            const auto separator{ value.find(':') };
            if (separator == std::string_view::npos || separator == 0) {
                throw std::invalid_argument{ "--request-server requires IPv4:PORT" };
            }
            const auto port{ parse_integer(value.substr(separator + 1), option, 1, std::numeric_limits<std::uint16_t>::max()) };
            options.request_server = MoldUdp64RequestServer{ std::string{ value.substr(0, separator) }, static_cast<std::uint16_t>(port) };
        } else if (!sending && option == "--timeout-ms") {
            options.timeout = std::chrono::milliseconds{
                parse_integer(value, option, 1, std::numeric_limits<int>::max())
            };
        } else {
            throw std::invalid_argument{ std::format("Unknown multicast option '{}'", option) };
        }
    }
    if (!backup.group.empty()) {
        if (backup.port == 0) {
            backup.port = options.endpoint.port;
        }
        options.backup = std::move(backup);
    } else if (backup.port != 0 || backup.interface_address != "0.0.0.0") {
        throw std::invalid_argument{ "Backup port and interface require --backup-group" };
    }
    return options;
}

void print_usage(std::ostream& output)
{
    output << std::format(
        "Usage: itch_replay <itch-file> [symbol [--book {}]\n"
        "[--ladder-base-cents CENTS] [--at HH:MM[:SS]]...] [--reader block|per-frame|read-ahead]\n"
        "itch_replay --inspect <itch-file> [--reader block|per-frame|read-ahead]\n"
        "itch_replay --all-symbols <itch-file> [--reader block|per-frame|read-ahead]\n"
        "itch_replay --mold-send <itch-file> <group> <port> [--interface IPv4] [--session NAME]\n"
        "    [--delay-us N | --packets-per-second N [--burst-packets N]] [--heartbeat-ms N]\n"
        "    [--request-port PORT] [--reply-packets N] [--drop-packet N]\n"
        "itch_replay --mold-receive <group> <port> [symbol] [--interface IPv4] [--session NAME]\n"
        "    [--timeout-ms N] [--receive-buffer BYTES] [--request-server IPv4:PORT] [--request-window N] [--multi-reply] [--live]\n"
        "    [--backup-group IPv4 [--backup-port PORT] [--backup-interface IPv4]]\n",
        book_names("|", "|")
    );
}

} // namespace itch::cli
