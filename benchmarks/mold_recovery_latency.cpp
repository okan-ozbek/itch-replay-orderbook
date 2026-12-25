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

std::size_t positive_count(const std::string_view text, const std::string_view label)
{
    std::size_t count{};
    const auto last{ text.data() + text.size() };
    const auto [end, error]{ std::from_chars(text.data(), last, count) };
    if (error != std::errc{} || end != last || count == 0) {
        throw std::invalid_argument{ std::format("{} must be a positive integer", label) };
    }
    return count;
}

struct BenchmarkCase
{
    itch::test::MoldRecoveryScenario scenario;
    std::vector<std::chrono::nanoseconds> samples;

    [[nodiscard]] std::chrono::nanoseconds measure() const
    {
        try {
            return itch::test::run_mold_recovery_scenario(scenario);
        }
        catch (const std::exception& error) {
            throw std::runtime_error{ std::format("{}-packet burst: {}", scenario.burst_packets, error.what()) };
        }
    }
};

} // namespace

int main(const int argc, char* argv[])
{
    if (argc < 2) {
        std::cerr << "Usage: itch_mold_recovery_latency <multi-symbol.itch> [samples [burst-packets ...]]\n";
        return EXIT_FAILURE;
    }

    try {
        const auto count{ argc >= 3 ? positive_count(argv[2], "Sample count") : std::size_t{ 200 } };
        std::vector<BenchmarkCase> cases;
        const auto add_case = [&](const std::size_t burst) {
            cases.push_back({ itch::test::make_mold_recovery_scenario(argv[1], burst), {} });
            cases.back().samples.reserve(count);
        };
        if (argc > 3) {
            for (int index{ 3 }; index < argc; ++index) {
                add_case(positive_count(argv[index], "Burst size"));
            }
        } else {
            for (const auto burst : itch::test::default_mold_recovery_bursts) {
                add_case(burst);
            }
        }

        constexpr int warmup_trials{ 5 };
        for (int trial{}; trial < warmup_trials; ++trial) {
            for (const auto& test_case : cases) {
                (void)test_case.measure();
            }
        }
        for (std::size_t trial{}; trial < count; ++trial) {
            // Rotate the starting case so each burst takes turns running first.
            const auto start{ trial % cases.size() };
            for (std::size_t index{}; index < cases.size(); ++index) {
                auto& test_case{ cases[(start + index) % cases.size()] };
                test_case.samples.push_back(test_case.measure());
            }
        }

        std::cout << "scenario,percentile,latency_us,samples\n";
        for (auto& test_case : cases) {
            std::ranges::sort(test_case.samples);
            for (const std::size_t percentile : { 50, 95, 99 }) {
                // Nearest rank without multiplying the full sample count.
                const auto rank{ count / 100 * percentile + (count % 100 * percentile + 99) / 100 };
                const std::chrono::duration<double, std::micro> latency{ test_case.samples[rank - 1] };
                std::cout << std::format(
                    "drop-{}-reorder-2,{},{:.3f},{}\n", test_case.scenario.burst_packets, percentile, latency.count(), count
                );
            }
        }
        return EXIT_SUCCESS;
    }
    catch (const std::exception& error) {
        std::cerr << std::format("MoldUDP64 recovery benchmark failed: {}\n", error.what());
        return EXIT_FAILURE;
    }
}
