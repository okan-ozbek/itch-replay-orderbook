#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <format>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

#include <benchmark/benchmark.h>

#include <itch/orderbook/apply_order_event.h>
#include <itch/orderbook/indexed_orderbook.h>
#include <itch/orderbook/ladder_window.h>
#include <itch/replay/replay.h>

namespace {

struct BookMemory
{
    std::size_t live_bytes{};
    std::size_t peak_bytes{};
};

thread_local BookMemory book_memory;

template <typename T>
struct CountingAllocator
{
    using value_type = T;

    CountingAllocator() noexcept = default;

    template <typename U>
    CountingAllocator(const CountingAllocator<U>&) noexcept {}

    [[nodiscard]]
    T* allocate(const std::size_t count)
    {
        auto* allocation{ std::allocator<T>{}.allocate(count) };

        book_memory.live_bytes += count * sizeof(T);
        book_memory.peak_bytes = std::max(book_memory.peak_bytes, book_memory.live_bytes);

        return allocation;
    }

    void deallocate(T* allocation, const std::size_t count) noexcept
    {
        book_memory.live_bytes -= count * sizeof(T);

        std::allocator<T>{}.deallocate(allocation, count);
    }

    template <typename U>
    bool operator==(const CountingAllocator<U>&) const noexcept
    {
        return true;
    }
};

void print_usage(std::ostream& output)
{
    output << "Usage: itch_replay_bench <itch-file> <symbol> [--ladder-base-cents CENTS] [Google Benchmark options]\n";
}

void print_help()
{
    print_usage(std::cout);

    benchmark::PrintDefaultHelp();
}

void report_ladder_window(const itch::LadderWindow window, const std::span<const itch::OrderEvent> events)
{
    std::size_t priced_updates{};
    std::size_t on_grid_updates{};
    for (const auto& event : events) {
        const auto price = std::visit([](const auto& update) -> std::optional<itch::Price> {
            if constexpr (requires { update.price; }) {
                return update.price;
            }
            return std::nullopt;
        }, event);

        if (price) {
            ++priced_updates;
            on_grid_updates += window.slot_for(*price).has_value();
        }
    }

    benchmark::AddCustomContext("ladder_min_price", std::to_string(window.min_price().units));
    benchmark::AddCustomContext("ladder_max_price", std::to_string(window.max_price().units));
    benchmark::AddCustomContext("ladder_tick_size", std::to_string(itch::LadderWindow::tick_units));
    benchmark::AddCustomContext("price_bearing_updates", std::to_string(priced_updates));
    benchmark::AddCustomContext("on_grid_price_bearing_updates", std::to_string(on_grid_updates));
}

template <typename Book, typename... Args>
std::size_t measure_peak_heap_bytes(const std::span<const itch::OrderEvent> events, const Args&... args)
{
    book_memory = {};

    {
        Book book{ args... };

        for (const auto& event : events) {
            itch::apply_order_event(event, book);
        }
    }

    if (book_memory.live_bytes != 0) {
        throw std::logic_error{ "Book memory accounting did not return to zero" };
    }

    return book_memory.peak_bytes;
}

template <typename Book, bool ReadQuotes, typename... Args>
void benchmark_book_updates(
    benchmark::State& state,
    const std::span<const itch::OrderEvent> events,
    const std::size_t peak_book_bytes,
    const Args&... args
)
{
    std::optional<Book> book;

    for (auto _ : state) {
        state.PauseTiming();
        book.emplace(args...);
        state.ResumeTiming();

        for (const auto& event : events) {
            itch::apply_order_event(event, *book);

            if constexpr (ReadQuotes) {
                auto bid{ book->best(itch::Side::BID) };
                auto ask{ book->best(itch::Side::ASK) };
                benchmark::DoNotOptimize(bid);
                benchmark::DoNotOptimize(ask);
            }
        }

        benchmark::DoNotOptimize(*book);
    }

    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(events.size()));
    state.counters["peak_book_bytes"] = static_cast<double>(peak_book_bytes);
}

template <typename Book, typename CountingBook, bool BenchmarkQuotes = false, typename... Args>
void register_book_benchmark(
    const std::string_view book_name,
    const std::span<const itch::OrderEvent> events,
    const Args&... args
)
{
    // Measure allocations in a separate replay so the timed book can use the standard allocator.
    const auto peak_book_bytes{ sizeof(Book) + measure_peak_heap_bytes<CountingBook>(events, args...) };

    benchmark::RegisterBenchmark(
        std::format("book_updates/{}", book_name), benchmark_book_updates<Book, false, Args...>,
        events, peak_book_bytes, args...
    )
        ->UseRealTime()
        ->Unit(benchmark::kMillisecond);

    if constexpr (BenchmarkQuotes) {
        benchmark::RegisterBenchmark(
            std::format("book_updates_and_quotes/{}", book_name), benchmark_book_updates<Book, true, Args...>,
            events, peak_book_bytes, args...
        )
            ->UseRealTime()
            ->Unit(benchmark::kMillisecond);
    }
}

} // namespace

int main(int argc, char* argv[])
{
    benchmark::Initialize(&argc, argv, print_help);

    if (
        (argc != 3 && argc != 5) ||
        std::string_view{ argv[1] }.starts_with("--") ||
        std::string_view{ argv[2] }.starts_with("--") ||
        (argc == 5 && std::string_view{ argv[3] } != "--ladder-base-cents")
    ) {
        print_usage(std::cerr);

        return EXIT_FAILURE;
    }

    try {
        const auto window{ argc == 5 ? itch::parse_ladder_base_cents(argv[4]) : itch::LadderWindow{} };
        std::ifstream input{ argv[1], std::ios::binary };

        if (!input) {
            throw std::runtime_error{ std::format("Could not open '{}'", argv[1]) };
        }

        const auto events{ itch::load_symbol_order_events(input, argv[2]) };

        if (events.empty()) {
            throw std::runtime_error{ std::format("Symbol '{}' has no displayed order events", argv[2]) };
        }

        auto dense_events{ events };
        const auto dense_reference_count{ itch::remap_order_references(dense_events) };

        benchmark::AddCustomContext("capture", argv[1]);
        benchmark::AddCustomContext("symbol", argv[2]);
        benchmark::AddCustomContext("order_updates", std::to_string(events.size()));
        benchmark::AddCustomContext("dense_references", std::to_string(dense_reference_count));
        report_ladder_window(window, events);

        register_book_benchmark<itch::Orderbook, itch::detail::MapBook<CountingAllocator>, true>(
            "map",
            std::span{ events }
        );

        register_book_benchmark<itch::SortedVectorOrderbook, itch::detail::SortedVectorBook<CountingAllocator>>(
            "sorted-vector",
            std::span{ events }
        );

        register_book_benchmark<itch::PriceLadderOrderbook, itch::detail::PriceLadderBook<CountingAllocator>>(
            "price-ladder",
            std::span{ events }, window
        );

        register_book_benchmark<itch::IndexedLadderOrderbook, itch::detail::IndexedLadderBook<CountingAllocator>, true>(
            "indexed-ladder",
            std::span{ events }, window
        );

        using CountingDenseIndex = itch::detail::DenseOrderIndex<CountingAllocator>;
        register_book_benchmark<
            itch::DenseIndexedLadderOrderbook,
            itch::detail::IndexedLadderBook<CountingAllocator, CountingDenseIndex>
        >("indexed-ladder-dense", std::span{ dense_events }, dense_reference_count, window);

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
