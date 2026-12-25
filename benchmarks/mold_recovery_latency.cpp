#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <format>
#include <iostream>
#include <iterator>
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
    std::size_t request_window;
    itch::MoldUdp64PacketStorage storage;
    std::vector<itch::test::MoldRecoveryTrial> samples;

    [[nodiscard]] itch::test::MoldRecoveryTrial measure() const
    {
        try {
            return itch::test::run_mold_recovery_scenario(scenario, request_window, storage);
        }
        catch (const std::exception& error) {
            throw std::runtime_error{ std::format(
                "{}-packet burst, window {}, {} storage: {}", scenario.burst_packets, request_window, storage_name(), error.what()
            ) };
        }
    }

    [[nodiscard]] std::string_view storage_name() const
    {
        return storage == itch::MoldUdp64PacketStorage::RING ? "ring" : "heap";
    }
};

double microseconds(const std::chrono::nanoseconds duration)
{
    return std::chrono::duration<double, std::micro>{ duration }.count();
}

template <typename Project>
void print_metric(const BenchmarkCase& test_case, const std::string_view name, Project project)
{
    std::vector<double> values;
    values.reserve(test_case.samples.size());
    std::ranges::transform(test_case.samples, std::back_inserter(values), project);
    std::ranges::sort(values);
    for (const std::size_t percentile : { 50, 95, 99 }) {
        const auto count{ values.size() };
        const auto rank{ count / 100 * percentile + (count % 100 * percentile + 99) / 100 };
        std::cout << std::format(
            "{},{},{},{},{},{},{:.3f},{}\n", test_case.scenario.burst_packets, test_case.scenario.queued_packets,
            test_case.request_window, test_case.storage_name(), name, percentile, values[rank - 1], count
        );
    }
}

} // namespace

int main(const int argc, char* argv[])
{
    if (argc < 2) {
        std::cerr << "Usage: itch_mold_recovery_latency <multi-symbol.itch> [samples [burst-packets ...]] [--queued N] [--compare]\n";
        return EXIT_FAILURE;
    }

    try {
        const bool has_count{ argc >= 3 && !std::string_view{ argv[2] }.starts_with("--") };
        const auto count{ has_count ? positive_count(argv[2], "Sample count") : std::size_t{ 200 } };
        std::size_t queued{};
        bool compare{};
        std::vector<std::size_t> bursts;
        for (int index{ has_count ? 3 : 2 }; index < argc; ++index) {
            if (std::string_view{ argv[index] } == "--queued" && index + 1 < argc) {
                queued = positive_count(argv[++index], "Queued packet count");
            } else if (std::string_view{ argv[index] } == "--compare") {
                compare = true;
            } else {
                bursts.push_back(positive_count(argv[index], "Burst size"));
            }
        }
        if (bursts.empty()) {
            bursts.assign(itch::test::default_mold_recovery_bursts.begin(), itch::test::default_mold_recovery_bursts.end());
        }
        std::vector<BenchmarkCase> cases;
        for (const auto burst : bursts) {
            const auto scenario{ itch::test::make_mold_recovery_scenario(argv[1], burst, queued) };
            const auto add = [&](const std::size_t window, const itch::MoldUdp64PacketStorage storage) {
                cases.push_back({ scenario, window, storage, {} });
                cases.back().samples.reserve(count);
            };
            add(1, itch::MoldUdp64PacketStorage::HEAP);
            if (compare) {
                add(4, itch::MoldUdp64PacketStorage::HEAP);
                add(1, itch::MoldUdp64PacketStorage::RING);
                add(4, itch::MoldUdp64PacketStorage::RING);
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

        std::cout << "burst_packets,queued_packets,request_window,storage,metric,percentile,value,samples\n";
        for (const auto& test_case : cases) {
            print_metric(test_case, "recovery_us", [](const auto& t) { return microseconds(t.latency); });
            print_metric(test_case, "request_work_us", [](const auto& t) { return microseconds(t.receiver.request_work); });
            print_metric(test_case, "requests_sent", [](const auto& t) { return static_cast<double>(t.requests_sent); });
            print_metric(test_case, "retries_sent", [](const auto& t) { return static_cast<double>(t.receiver.retries_sent); });
            print_metric(test_case, "peak_requests_in_flight", [](const auto& t) {
                return static_cast<double>(t.receiver.peak_requests_in_flight);
            });
            print_metric(test_case, "mean_reply_turnaround_us", [](const auto& t) {
                return t.receiver.matched_replies == 0 ? 0.0
                    : microseconds(t.receiver.reply_turnaround) / static_cast<double>(t.receiver.matched_replies);
            });
            print_metric(test_case, "socket_wait_us", [](const auto& t) { return microseconds(t.receiver.socket_wait); });
            print_metric(test_case, "book_catch_up_us", [](const auto& t) { return microseconds(t.receiver.book_catch_up); });
            print_metric(test_case, "sender_store_us", [](const auto& t) { return microseconds(t.sender.store_time); });
            print_metric(test_case, "sender_store_allocations", [](const auto& t) { return static_cast<double>(t.sender.heap_allocations); });
            print_metric(test_case, "sender_store_bytes", [](const auto& t) { return static_cast<double>(t.sender.bytes_copied); });
            print_metric(test_case, "sender_store_packets", [](const auto& t) { return static_cast<double>(t.sender.packets_stored); });
            print_metric(test_case, "receiver_store_us", [](const auto& t) { return microseconds(t.receiver.pending_packets.store_time); });
            print_metric(test_case, "receiver_store_allocations", [](const auto& t) {
                return static_cast<double>(t.receiver.pending_packets.heap_allocations);
            });
            print_metric(test_case, "receiver_store_bytes", [](const auto& t) {
                return static_cast<double>(t.receiver.pending_packets.bytes_copied);
            });
            print_metric(test_case, "receiver_store_packets", [](const auto& t) {
                return static_cast<double>(t.receiver.pending_packets.packets_stored);
            });
        }
        return EXIT_SUCCESS;
    }
    catch (const std::exception& error) {
        std::cerr << std::format("MoldUDP64 recovery benchmark failed: {}\n", error.what());
        return EXIT_FAILURE;
    }
}
