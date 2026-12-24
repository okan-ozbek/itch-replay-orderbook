#include "cli_options.h"

#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <format>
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

} // namespace

Mode select_mode(const int argc, char* argv[])
{
    if (argc > 1 && std::string_view{ argv[1] } == "--inspect") {
        return Mode::INSPECT;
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

void print_usage(std::ostream& output)
{
    output << std::format(
        "Usage: itch_replay <itch-file> [symbol [--book {}]\n"
        "[--ladder-base-cents CENTS] [--at HH:MM[:SS]]...] [--reader block|per-frame|read-ahead]\n"
        "itch_replay --inspect <itch-file> [--reader block|per-frame|read-ahead]\n",
        book_names("|", "|")
    );
}

} // namespace itch::cli
