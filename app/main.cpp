//
// Created by Okan Özbek on 11/12/2026.
//

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <format>
#include <fstream>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "../include/inspect.h"
#include "../include/replay.h"

namespace {

std::vector<std::byte> read_file(const char* path)
{
    std::ifstream input{ path, std::ios::binary | std::ios::ate };

    if (!input) {
        throw std::runtime_error{ std::format("Could not open '{}'", path) };
    }

    const std::streamoff size{ input.tellg() };

    if (!std::in_range<std::size_t>(size) || !std::in_range<std::streamsize>(size)) {
        throw std::runtime_error{ std::format("Could not determine a readable size for '{}'", path) };
    }

    std::vector<std::byte> bytes(size);
    input.seekg(0);

    if (!bytes.empty()) {
        input.read(reinterpret_cast<char*>(bytes.data()), size);
    }

    if (!input) {
        throw std::runtime_error{ std::format("Could not read '{}'", path) };
    }

    return bytes;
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

void print_symbol_quotes(const ByteBuffer bytes, const std::string_view symbol)
{
    SymbolOrderbooks books{};
    replay(bytes, books);

    const auto entry = std::ranges::find_if(books, [symbol](const auto& item) {
        return item.second.symbol == symbol;
    });
    if (entry == books.end()) {
        throw std::runtime_error{ std::format("Symbol '{}' is absent from the Stock Directory", symbol) };
    }

    std::cout << std::format("Symbol: {}\n", entry->second.symbol);
    print_quotes(entry->second.book);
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

void inspect_file(const char* path)
{
    std::ifstream input{ path, std::ios::binary };
    if (!input) {
        throw std::runtime_error{ std::format("Could not open '{}'", path) };
    }

    print_message_counts(inspect(input));
}

} // namespace

int main(const int argc, char* argv[])
{
    const bool inspect_mode{ argc > 1 && std::string_view{ argv[1] } == "--inspect" };
    if ((argc != 2 && argc != 3) || (inspect_mode && argc != 3)) {
        std::cerr << "Usage: itch_replay <itch-file> [symbol]\n"
                     "       itch_replay --inspect <itch-file>\n";
        return EXIT_FAILURE;
    }

    try {
        if (inspect_mode) {
            inspect_file(argv[2]);
            return EXIT_SUCCESS;
        }

        const auto bytes{ read_file(argv[1]) };
        std::cout << std::format("Read {} bytes\n", bytes.size());

        if (argc == 3) {
            print_symbol_quotes(bytes, argv[2]);
        } else {
            Orderbook book{};
            replay(bytes, book);
            print_quotes(book);
        }
    } catch (const std::exception& error) {
        std::cerr << std::format("{} failed: {}\n", inspect_mode ? "Inspection" : "Replay", error.what());

        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
