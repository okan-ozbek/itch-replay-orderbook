//
// Created by Okan Özbek on 11/12/2026.
//

#include <cstddef>
#include <cstdlib>
#include <exception>
#include <format>
#include <fstream>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string_view>

#include "../include/inspect.h"
#include "../include/replay.h"

namespace {

std::ifstream open_input(const char* path)
{
    std::ifstream input{ path, std::ios::binary };
    if (!input) {
        throw std::runtime_error{ std::format("Could not open '{}'", path) };
    }
    return input;
}

void print_quote(std::string_view label, Side side, Orderbook& book)
{
    if (const auto quote{ book.best(side) }) {
        const auto [price, quantity]{ *quote };

        std::cout << std::format("{}: {} shares at {}\n", label, quantity, price);
    } else {
        std::cout << std::format("{}: empty\n", label);
    }
}

void print_quotes(Orderbook& book)
{
    print_quote("BID", Side::BID, book);
    print_quote("ASK", Side::ASK, book);
}

void print_message_counts(const MessageCounts& counts)
{
    const auto total{ std::accumulate(counts.begin(), counts.end(), std::size_t{}) };
    std::cout << std::format("Messages: {}\n", total);

    constexpr std::size_t first_visible_ascii{ 0x21 };
    constexpr std::size_t last_visible_ascii{ 0x7E };
    for (std::size_t type{}; type < counts.size(); ++type) {
        const auto count{ counts[type] };
        if (count == 0) {
            continue;
        }

        if (type >= first_visible_ascii && type <= last_visible_ascii) {
            std::cout << std::format("{}: {}\n", static_cast<char>(type), count);
        } else {
            std::cout << std::format("0x{:02X}: {}\n", type, count);
        }
    }
}

} // namespace

int main(const int argc, char* argv[])
{
    const bool inspect_mode{ argc > 1 && std::string_view{ argv[1] } == "--inspect" };

    if (
        (argc != 2 && argc != 3) ||
        (inspect_mode && argc != 3)
    ) {
        std::cerr << "Usage: itch_replay <itch-file> [symbol]\n       itch_replay --inspect <itch-file>\n";
        return EXIT_FAILURE;
    }

    try {
        auto input{ open_input(inspect_mode ? argv[2] : argv[1]) };

        if (inspect_mode) {
            print_message_counts(inspect(input));
        }
        else if (argc == 3) {
            const std::string_view symbol{ argv[2] };
            auto book{ replay_symbol(input, symbol) };
            std::cout << std::format("Symbol: {}\n", symbol);
            print_quotes(book);
        }
        else {
            Orderbook book{};
            replay(input, book);
            print_quotes(book);
        }
    }
    catch (const std::exception& error) {
        std::cerr << std::format("{} failed: {}\n", inspect_mode ? "Inspection" : "Replay", error.what());

        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
