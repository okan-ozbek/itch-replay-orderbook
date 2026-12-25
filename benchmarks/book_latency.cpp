#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <fstream>
#include <iostream>
#include <random>
#include <span>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_M_X64)
#include <immintrin.h>
#include <intrin.h>
#elif defined(__x86_64__)
#include <x86intrin.h>
#endif

#include <benchmark/benchmark.h>

#include <itch/orderbook/apply_order_event.h>
#include <itch/orderbook/indexed_orderbook.h>
#include <itch/orderbook/ladder_window.h>
#include <itch/replay/replay.h>

namespace {

using WallClock = std::chrono::steady_clock;

struct Timestamp
{
    std::uint64_t ticks;
    unsigned int cpu;
};

#if defined(__x86_64__) || defined(_M_X64)
Timestamp read_timestamp()
{
    std::atomic_signal_fence(std::memory_order_seq_cst);
    unsigned int cpu;
    const auto ticks{ __rdtscp(&cpu) };
    _mm_lfence();
    std::atomic_signal_fence(std::memory_order_seq_cst);
    return { ticks, cpu };
}

double nanoseconds_per_tick()
{
    using namespace std::chrono_literals;
    const auto wall_start{ WallClock::now() };
    const auto start{ read_timestamp() };
    std::this_thread::sleep_for(200ms);
    const auto finish{ read_timestamp() };
    const auto wall_elapsed{ WallClock::now() - wall_start };
    return std::chrono::duration<double, std::nano>{ wall_elapsed }.count() /
        static_cast<double>(finish.ticks - start.ticks);
}
#else
Timestamp read_timestamp()
{
    std::atomic_signal_fence(std::memory_order_seq_cst);
    const auto elapsed{ WallClock::now().time_since_epoch() };

    std::atomic_signal_fence(std::memory_order_seq_cst);
    const auto ticks{ std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() };

    return { static_cast<std::uint64_t>(ticks), 0 };
}

double nanoseconds_per_tick()
{
    return 1.0;
}
#endif

constexpr std::size_t sample_stride{ 8 };
constexpr std::size_t passes{ 5 };

void record_sample(std::vector<std::uint64_t>& samples, const Timestamp start, const Timestamp finish)
{
    if (start.cpu == finish.cpu && finish.ticks >= start.ticks) {
        samples.push_back(finish.ticks - start.ticks);
    }
}

void print_percentiles(
    const std::string_view name,
    const std::span<const std::uint64_t> samples,
    const double tick_ns
)
{
    if (samples.empty()) {
        throw std::runtime_error{ "No latency samples collected" };
    }

    constexpr std::uint64_t basis_points_per_unit{ 10'000 };
    constexpr std::uint64_t percentiles[]{ 5'000, 9'900, 9'990, 9'999 };
    for (const auto percentile : percentiles) {
        // Nearest rank in hundredths of a percent, rounded up to a sample index.
        const auto rank{ (percentile * samples.size() + basis_points_per_unit - 1) / basis_points_per_unit };
        const auto ticks{ samples[static_cast<std::size_t>(rank - 1)] };

        std::cout << std::format("{},{:.2f},{:.2f},{}\n", name, static_cast<double>(percentile) / 100.0,
            static_cast<double>(ticks) * tick_ns, samples.size());
    }
}

void write_latency_results(
    const std::string_view name,
    std::vector<std::uint64_t>& samples,
    const double tick_ns,
    std::ofstream& counts
)
{
    std::ranges::sort(samples);
    print_percentiles(name, samples, tick_ns);

    if (!counts.is_open()) {
        return;
    }

    for (auto first{ samples.cbegin() }; first != samples.cend();) {
        const auto next{ std::upper_bound(first, samples.cend(), *first) };
        counts << std::format("{},{:.2f},{}\n", name, static_cast<double>(*first) * tick_ns, next - first);
        first = next;
    }
}

std::vector<std::size_t> sample_positions(const std::size_t event_count)
{
    std::minstd_rand random{ 42 };
    std::vector<std::size_t> positions;

    for (std::size_t base{ 0 }; base < event_count; base += sample_stride) {
        const auto width{ std::min(sample_stride, event_count - base) };

        positions.push_back(base + random() % width);
    }

    return positions;
}

template <typename Book, typename... Args>
void measure_book(
    const std::string_view name,
    const std::span<const itch::OrderEvent> events,
    const std::span<const std::size_t> positions,
    const double tick_ns,
    std::ofstream& counts,
    const Args&... args
)
{
    {
        Book book{ args... };

        for (const auto& event : events) {
            itch::apply_order_event(event, book);
        }

        benchmark::DoNotOptimize(book);
    }

    std::vector<std::uint64_t> samples;
    samples.reserve(positions.size() * passes);

    for (std::size_t pass{ 0 }; pass < passes; ++pass) {
        Book book{ args... };
        std::size_t cursor{ 0 };

        for (const auto position : positions) {
            while (cursor < position) {
                itch::apply_order_event(events[cursor++], book);
            }

            const auto& event{ events[cursor++] };
            const auto start{ read_timestamp() };

            itch::apply_order_event(event, book);

            const auto finish{ read_timestamp() };
            record_sample(samples, start, finish);
        }

        while (cursor < events.size()) {
            itch::apply_order_event(events[cursor++], book);
        }

        benchmark::DoNotOptimize(book);
    }

    write_latency_results(name, samples, tick_ns, counts);
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc < 3 || (argc - 3) % 2 != 0) {
        std::cerr << "Usage: itch_replay_latency <itch-file> <symbol> [--counts <csv-file>] [--ladder-base-cents CENTS]\n";

        return EXIT_FAILURE;
    }

    try {
        itch::LadderWindow window;
        const char* counts_path{};
        for (int index{ 3 }; index < argc; index += 2) {
            const std::string_view option{ argv[index] };
            if (option == "--counts") {
                counts_path = argv[index + 1];
            }
            else if (option == "--ladder-base-cents") {
                window = itch::parse_ladder_base_cents(argv[index + 1]);
            }
            else {
                throw std::invalid_argument{ std::format("Unknown latency option '{}'", option) };
            }
        }

        std::ifstream input{ argv[1], std::ios::binary };

        if (!input) {
            throw std::runtime_error{ std::format("Could not open '{}'", argv[1]) };
        }

        auto events{ itch::load_symbol_order_events(input, argv[2]) };

        if (events.empty()) {
            throw std::runtime_error{ std::format("Symbol '{}' has no displayed order events", argv[2]) };
        }

        std::ofstream counts;

        if (counts_path) {
            counts.exceptions(std::ios::failbit | std::ios::badbit);
            counts.open(counts_path);
            counts << "book,ns,count\n";
        }

        const auto positions{ sample_positions(events.size()) };
        const auto tick_ns{ nanoseconds_per_tick() };
        std::vector<std::uint64_t> timer_samples;

        timer_samples.reserve(100'000);

        for (std::size_t sample{ 0 }; sample < 100'000; ++sample) {
            const auto start{ read_timestamp() };
            const auto finish{ read_timestamp() };

            record_sample(timer_samples, start, finish);
        }

        std::cout << "book,percentile,ns,samples\n";
        write_latency_results("timer", timer_samples, tick_ns, counts);
        measure_book<itch::Orderbook>("map", events, positions, tick_ns, counts);
        measure_book<itch::SortedVectorOrderbook>("sorted-vector", events, positions, tick_ns, counts);
        measure_book<itch::PriceLadderOrderbook>("price-ladder", events, positions, tick_ns, counts, window);
        measure_book<itch::IndexedLadderOrderbook>("indexed-ladder", events, positions, tick_ns, counts, window);

        const auto dense_reference_count{ itch::remap_order_references(events) };
        measure_book<itch::DenseIndexedLadderOrderbook>(
            "indexed-ladder-dense", events, positions, tick_ns, counts, dense_reference_count, window
        );

        if (counts.is_open()) {
            counts.close();
        }
    }
    catch (const std::exception& error) {
        std::cerr << std::format("Latency run failed: {}\n", error.what());

        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
