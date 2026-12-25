#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <format>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "mold_udp64_recovery_scenario.h"

namespace {

std::size_t sample_count(const std::string_view text)
{
    std::size_t count{};
    const auto last{ text.data() + text.size() };
    const auto [end, error]{ std::from_chars(text.data(), last, count) };
    if (error != std::errc{} || end != last || count == 0) {
        throw std::invalid_argument{ "Sample count must be a positive integer" };
    }
    return count;
}

} // namespace

int main(const int argc, char* argv[])
{
    if (argc < 2 || argc > 3) {
        std::cerr << "Usage: itch_mold_recovery_latency <multi-symbol.itch> [samples]\n";
        return EXIT_FAILURE;
    }

    try {
        const auto count{ argc == 3 ? sample_count(argv[2]) : std::size_t{ 200 } };
        const auto capture{ itch::test::make_mold_recovery_capture(argv[1]) };
        std::vector<std::chrono::nanoseconds> samples;
        samples.reserve(count);

        constexpr int warmup_trials{ 5 };
        for (int trial{}; trial < warmup_trials; ++trial) {
            itch::test::run_mold_recovery_scenario(capture);
        }
        for (std::size_t trial{}; trial < count; ++trial) {
            samples.push_back(itch::test::run_mold_recovery_scenario(capture));
        }
        std::ranges::sort(samples);

        std::cout << "scenario,percentile,latency_us,samples\n";
        for (const std::size_t percentile : { 50, 95, 99 }) {
            // Nearest rank, splitting the quotient and remainder to avoid multiplication overflow.
            const auto rank{ count / 100 * percentile + (count % 100 * percentile + 99) / 100 };
            const std::chrono::duration<double, std::micro> latency{ samples[rank - 1] };
            std::cout << std::format("drop-3-reorder-2,{},{:.3f},{}\n", percentile, latency.count(), count);
        }
        return EXIT_SUCCESS;
    }
    catch (const std::exception& error) {
        std::cerr << std::format("MoldUDP64 recovery benchmark failed: {}\n", error.what());
        return EXIT_FAILURE;
    }
}
