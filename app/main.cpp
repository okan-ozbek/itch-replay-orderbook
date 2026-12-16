//
// Created by Okan Özbek on 11/12/2026.
//

#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <itch/orderbook/indexed_orderbook.h>
#include <itch/replay/inspect.h>
#include <itch/replay/replay.h>

namespace {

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
    itch::FrameReader reader{ itch::FrameReader::BLOCK };
    std::vector<itch::ItchTimestamp> checkpoint_times;
};

std::ifstream open_input(const char* path)
{
    std::ifstream input{ path, std::ios::binary };

    if (!input) {
        throw std::runtime_error{ std::format("Could not open '{}'", path) };
    }

    return input;
}

itch::ItchTimestamp parse_checkpoint_time(const std::string_view time)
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

itch::FrameReader parse_frame_reader(const std::string_view reader)
{
    if (reader == "block") {
        return itch::FrameReader::BLOCK;
    }

    if (reader == "per-frame") {
        return itch::FrameReader::PER_FRAME;
    }

    if (reader == "read-ahead") {
        return itch::FrameReader::READ_AHEAD;
    }

    throw std::runtime_error{ std::format("Unknown reader '{}'. Use block, per-frame, or read-ahead", reader) };
}

BookImplementation parse_book_implementation(const std::string_view book)
{
    if (book == "map") {
        return BookImplementation::MAP;
    }

    if (book == "sorted-vector") {
        return BookImplementation::SORTED_VECTOR;
    }

    if (book == "price-ladder") {
        return BookImplementation::PRICE_LADDER;
    }

    if (book == "indexed-ladder") {
        return BookImplementation::INDEXED_LADDER;
    }

    if (book == "indexed-ladder-dense") {
        return BookImplementation::DENSE_INDEXED_LADDER;
    }

    throw std::runtime_error{
        std::format("Unknown book '{}'. Use map, sorted-vector, price-ladder, indexed-ladder, or indexed-ladder-dense", book)
    };
}

ReplayOptions parse_replay_options(const int argc, char* argv[], const int first_option, const bool symbol_replay)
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

        if (!symbol_replay && (option == "--at" || option == "--book")) {
            throw std::runtime_error{ std::format("{} requires a replay symbol", option) };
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
            throw std::runtime_error{ "--book requires map, sorted-vector, price-ladder, indexed-ladder, or indexed-ladder-dense" };
        }

        options.book = parse_book_implementation(argv[index + 1]);
    }

    return options;
}

void print_quote(const std::string_view label, const itch::BestQuote& quote, const bool decimal_prices = false)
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

template <typename Book>
void print_quotes(const Book& book)
{
    print_quote("BID", book.best(itch::Side::BID));
    print_quote("ASK", book.best(itch::Side::ASK));
}

void print_checkpoint(const itch::BookCheckpoint& checkpoint)
{
    const std::chrono::hh_mm_ss time{ std::chrono::floor<std::chrono::seconds>(checkpoint.time) };

    std::cout << std::format(
        "Checkpoint {:02}:{:02}:{:02} ET\n", time.hours().count(), time.minutes().count(), time.seconds().count()
    );

    print_quote("BID", checkpoint.bid, true);
    print_quote("ASK", checkpoint.ask, true);
}

template <typename Book>
void print_symbol_replay(const std::string_view symbol, const itch::BookReplayResult<Book>& result)
{
    const auto& [book, checkpoints]{ result };

    std::cout << std::format("Symbol: {}\n", symbol);

    for (const auto& checkpoint : checkpoints) {
        print_checkpoint(checkpoint);
    }

    if (!checkpoints.empty()) {
        std::cout << "Final quote\n";
    }

    print_quotes(book);
}

void print_message_counts(const itch::MessageCounts& counts)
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

bool is_inspect_mode(const int argc, char* argv[])
{
    return
        argc > 1 &&
        std::string_view{ argv[1] } == "--inspect";
}

bool is_replay_symbol(const int argc, char* argv[])
{
    return
        !is_inspect_mode(argc, argv) &&
        argc > 2 &&
        !std::string_view{ argv[2] }.starts_with("--");
}

} // namespace

int main(const int argc, char* argv[])
{
    const bool inspect_mode{ is_inspect_mode(argc, argv) };
    const bool symbol_replay{ is_replay_symbol(argc, argv) };
    const int first_option{ inspect_mode || symbol_replay ? 3 : 2 };

    if (argc < first_option || (argc - first_option) % 2 != 0) {
        std::cerr << std::format(
        "{}\n{}\n{}\n",
            "Usage: itch_replay <itch-file> [symbol [--book map|sorted-vector|price-ladder|indexed-ladder|indexed-ladder-dense]",
            "[--at HH:MM[:SS]]...] [--reader block|per-frame|read-ahead]",
            "itch_replay --inspect <itch-file> [--reader block|per-frame|read-ahead]"
        );

        return EXIT_FAILURE;
    }

    try {
        auto [book, reader, checkpoint_times]{ parse_replay_options(argc, argv, first_option, symbol_replay) };
        const auto* path{ inspect_mode ? argv[2] : argv[1] };

        if (reader == itch::FrameReader::READ_AHEAD && !std::filesystem::is_regular_file(path)) {
            throw std::runtime_error{ "The read-ahead reader requires a regular file" };
        }

        auto input{ open_input(path) };

        if (inspect_mode) {
            print_message_counts(itch::inspect(input, reader));

            return EXIT_SUCCESS;
        }

        if (symbol_replay) {
            const std::string_view symbol{ argv[2] };

            switch (book) {
            case BookImplementation::SORTED_VECTOR:
                print_symbol_replay(
                    symbol,
                    itch::replay_symbol<itch::SortedVectorOrderbook>(input, symbol, std::move(checkpoint_times), reader)
                );
                break;
            case BookImplementation::PRICE_LADDER:
                print_symbol_replay(
                    symbol,
                    itch::replay_symbol<itch::PriceLadderOrderbook>(input, symbol, std::move(checkpoint_times), reader)
                );
                break;
            case BookImplementation::INDEXED_LADDER:
                print_symbol_replay(
                    symbol,
                    itch::replay_symbol<itch::IndexedLadderOrderbook>(input, symbol, std::move(checkpoint_times), reader)
                );
                break;
            case BookImplementation::DENSE_INDEXED_LADDER:
                print_symbol_replay(
                    symbol,
                    itch::replay_dense_symbol(input, symbol, std::move(checkpoint_times), reader)
                );
                break;
            default:
                print_symbol_replay(
                    symbol,
                    itch::replay_symbol(input, symbol, std::move(checkpoint_times), reader)
                );
                break;
            }

            return EXIT_SUCCESS;
        }


        itch::Orderbook single_book{};

        itch::replay(input, single_book, reader);
        print_quotes(single_book);

        return EXIT_SUCCESS;
    }
    catch (const std::exception& error) {
        std::cerr << std::format("{} failed: {}\n", inspect_mode ? "Inspection" : "Replay", error.what());

        return EXIT_FAILURE;
    }
}
