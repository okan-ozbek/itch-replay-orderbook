#include <cstdint>
#include <cstdlib>
#include <exception>
#include <format>
#include <fstream>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

#include <benchmark/benchmark.h>

#include "../include/replay.h"

namespace {

void print_usage(std::ostream& output)
{
    output << "Usage: itch_replay_bench <itch-file> <symbol> [Google Benchmark options]\n";
}

void print_help()
{
    print_usage(std::cout);
    benchmark::PrintDefaultHelp();
}

template <typename Book>
void benchmark_book_updates(
    benchmark::State& state,
    const std::span<const itch::OrderEvent> events
)
{
    std::optional<Book> book;

    for (auto _ : state) {
        state.PauseTiming();
        book.emplace();
        state.ResumeTiming();

        for (const auto& event : events) {
            itch::apply_order_event(event, *book);
        }

        benchmark::DoNotOptimize(*book);
    }

    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(events.size()));
}

} // namespace

int main(int argc, char* argv[])
{
    benchmark::Initialize(&argc, argv, print_help);

    if (
        argc != 3 ||
        std::string_view{ argv[1] }.starts_with("--") ||
        std::string_view{ argv[2] }.starts_with("--")
    ) {
        print_usage(std::cerr);
        return EXIT_FAILURE;
    }

    try {
        std::ifstream input{ argv[1], std::ios::binary };

        if (!input) {
            throw std::runtime_error{ std::format("Could not open '{}'", argv[1]) };
        }

        const auto events{ load_symbol_order_events(input, argv[2]) };

        if (events.empty()) {
            throw std::runtime_error{ std::format("Symbol '{}' has no displayed order events", argv[2]) };
        }

        benchmark::AddCustomContext("capture", argv[1]);
        benchmark::AddCustomContext("symbol", argv[2]);
        benchmark::AddCustomContext("order_updates", std::to_string(events.size()));

        benchmark::RegisterBenchmark(
            "book_updates/map",
            benchmark_book_updates<Orderbook>,
            std::span{ events }
        )
            ->UseRealTime()
            ->Unit(benchmark::kMillisecond);

        benchmark::RegisterBenchmark(
            "book_updates/sorted-vector",
            benchmark_book_updates<SortedVectorOrderbook>,
            std::span{ events }
        )
            ->UseRealTime()
            ->Unit(benchmark::kMillisecond);

        const auto benchmarks_run{ benchmark::RunSpecifiedBenchmarks() };
        benchmark::Shutdown();

        return benchmarks_run == 0 ? EXIT_FAILURE : EXIT_SUCCESS;
    }
    catch (const std::exception& error) {
        std::cerr << std::format("Benchmark failed: {}\n", error.what());
        benchmark::Shutdown();

        return EXIT_FAILURE;
    }
}
