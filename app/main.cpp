//
// Created by Okan Özbek on 11/12/2026.
//

#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <itch/orderbook/indexed_orderbook.h>
#include <itch/replay/inspect.h>
#include <itch/replay/replay.h>

#include "cli_options.h"
#include "output.h"

namespace {

std::ifstream open_input(const char* path)
{
    std::ifstream input{ path, std::ios::binary };

    if (!input) {
        throw std::runtime_error{ std::format("Could not open '{}'", path) };
    }

    return input;
}

int run_multicast(const int argc, char* argv[], const itch::cli::Mode mode)
{
    const bool sending{ mode == itch::cli::Mode::MOLD_SEND };
    const bool has_symbol{ !sending && argc > 4 && !std::string_view{ argv[4] }.starts_with("--") };
    const int first_option{ sending || has_symbol ? 5 : 4 };
    if (argc < first_option || (argc - first_option) % 2 != 0) {
        itch::cli::print_usage(std::cerr);
        return EXIT_FAILURE;
    }

    try {
        const auto options{ itch::cli::parse_multicast_options(argc, argv, first_option, mode) };
        if (sending) {
            auto input{ open_input(argv[2]) };
            const auto session{ options.session.value_or(itch::make_mold_udp64_session("REPLAY")) };
            itch::MoldUdp64Sender sender{ options.endpoint, options.request_port };
            sender.send(input, session, { options.packet_delay, options.drop_packet });
            return EXIT_SUCCESS;
        }

        itch::MoldUdp64Receiver receiver{ options.endpoint, options.timeout };
        if (options.request_server) {
            receiver.recover_from(*options.request_server);
        }
        std::cerr << std::format("Joined multicast group {}:{}\n", options.endpoint.group, receiver.port());
        const auto symbol{ has_symbol ? std::optional<std::string_view>{ argv[4] } : std::nullopt };
        itch::ReplayDiagnostics diagnostics;
        const auto book{ itch::replay_mold_udp64(receiver, symbol, options.session, &diagnostics) };
        const auto bid{ book.best(itch::Side::BID) };
        const auto ask{ book.best(itch::Side::ASK) };

        if (symbol) {
            itch::cli::print_symbol_replay(*symbol, {}, bid, ask);
        } else {
            itch::cli::print_quotes(bid, ask);
        }
        itch::cli::print_replay_diagnostics(diagnostics);
        return EXIT_SUCCESS;
    }
    catch (const std::exception& error) {
        std::cerr << std::format("MoldUDP64 {} failed: {}\n", sending ? "send" : "receive", error.what());
        return EXIT_FAILURE;
    }
}

} // namespace

int main(const int argc, char* argv[])
{
    const auto mode{ itch::cli::select_mode(argc, argv) };
    if (mode == itch::cli::Mode::MOLD_SEND || mode == itch::cli::Mode::MOLD_RECEIVE) {
        return run_multicast(argc, argv, mode);
    }
    const bool inspect_mode{ mode == itch::cli::Mode::INSPECT };
    const bool symbol_replay{ mode == itch::cli::Mode::SYMBOL_REPLAY };
    const int first_option{ inspect_mode || symbol_replay ? 3 : 2 };

    if (argc < first_option || (argc - first_option) % 2 != 0) {
        itch::cli::print_usage(std::cerr);

        return EXIT_FAILURE;
    }

    try {
        auto [book, reader, checkpoint_times, ladder_window]{ itch::cli::parse_replay_options(argc, argv, first_option, mode) };
        const auto* path{ inspect_mode ? argv[2] : argv[1] };

        if (reader == itch::FrameReader::READ_AHEAD && !std::filesystem::is_regular_file(path)) {
            throw std::runtime_error{ "The read-ahead reader requires a regular file" };
        }

        auto input{ open_input(path) };

        if (inspect_mode) {
            itch::cli::print_message_counts(itch::inspect(input, reader));

            return EXIT_SUCCESS;
        }

        itch::ReplayDiagnostics diagnostics;
        if (symbol_replay) {
            const std::string_view symbol{ argv[2] };
            const auto window{ ladder_window.value_or(itch::LadderWindow{}) };

            switch (book) {
            case itch::cli::BookImplementation::SORTED_VECTOR:
                itch::cli::print_symbol_replay(
                    symbol,
                    itch::replay_symbol(
                        input, symbol, std::move(checkpoint_times), reader, itch::SortedVectorOrderbook{}, &diagnostics
                    )
                );
                break;
            case itch::cli::BookImplementation::PRICE_LADDER:
                itch::cli::print_symbol_replay(
                    symbol,
                    itch::replay_symbol(
                        input, symbol, std::move(checkpoint_times), reader, itch::PriceLadderOrderbook{ window }, &diagnostics
                    )
                );
                break;
            case itch::cli::BookImplementation::INDEXED_LADDER:
                itch::cli::print_symbol_replay(
                    symbol,
                    itch::replay_symbol(
                        input, symbol, std::move(checkpoint_times), reader, itch::IndexedLadderOrderbook{ window }, &diagnostics
                    )
                );
                break;
            case itch::cli::BookImplementation::DENSE_INDEXED_LADDER:
                itch::cli::print_symbol_replay(
                    symbol,
                    itch::replay_dense_symbol(input, symbol, std::move(checkpoint_times), reader, window, &diagnostics)
                );
                break;
            default:
                itch::cli::print_symbol_replay(
                    symbol,
                    itch::replay_symbol(input, symbol, std::move(checkpoint_times), reader, itch::Orderbook{}, &diagnostics)
                );
                break;
            }

            itch::cli::print_replay_diagnostics(diagnostics);
            return EXIT_SUCCESS;
        }

        itch::Orderbook single_book{};

        itch::replay(input, single_book, reader, &diagnostics);
        itch::cli::print_quotes(single_book.best(itch::Side::BID), single_book.best(itch::Side::ASK));
        itch::cli::print_replay_diagnostics(diagnostics);

        return EXIT_SUCCESS;
    }
    catch (const std::exception& error) {
        std::cerr << std::format("{} failed: {}\n", inspect_mode ? "Inspection" : "Replay", error.what());

        return EXIT_FAILURE;
    }
}
