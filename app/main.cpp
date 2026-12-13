//
// Created by Okan Özbek on 11/12/2026.
//

#include <cstddef>
#include <cstdlib>
#include <exception>
#include <format>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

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

} // namespace

int main(const int argc, char* argv[])
{
    if (argc != 2) {
        std::cerr << "Usage: itch_replay <itch-file>\n";
        return EXIT_FAILURE;
    }

    try {
        const auto bytes{ read_file(argv[1]) };
        std::cout << std::format("Read {} bytes\n", bytes.size());

        Orderbook book{};
        replay(bytes, book);

        print_quote("BID", Side::BID, book);
        print_quote("ASK", Side::ASK, book);
    } catch (const std::exception& error) {
        std::cerr << std::format("Replay failed: {}\n", error.what());

        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
