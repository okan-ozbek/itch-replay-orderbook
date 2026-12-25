#include <charconv>
#include <algorithm>
#include <chrono>
#include <format>
#include <fstream>
#include <future>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include <itch/replay/replay.h>

namespace {

struct EndOfSample {};

std::string capture_prefix(std::istream& input, std::size_t& messages, const bool latency)
{
    constexpr auto capacity{ 2 * itch::MoldUdp64Sender::replay_cache_capacity };
    std::string capture;
    capture.reserve(capacity);
    try {
        itch::detail::for_each_block_frame(input, [&](const itch::ByteBuffer payload) {
            if (capture.size() + 2 + payload.size() > capacity) {
                throw EndOfSample{};
            }
            capture.push_back(static_cast<char>(payload.size() >> 8));
            capture.push_back(static_cast<char>(payload.size() & 0xff));
            capture.append(reinterpret_cast<const char*>(payload.data()), payload.size());
            ++messages;
        });
    } catch (const EndOfSample&) {
    }
    if (!latency && capture.size() <= itch::MoldUdp64Sender::replay_cache_capacity) {
        throw std::runtime_error{ "Load capture must exceed the retransmission cache" };
    }
    return capture;
}

unsigned parse_rate(const std::string_view text)
{
    unsigned rate{};
    const auto [end, error]{ std::from_chars(text.data(), text.data() + text.size(), rate) };
    if (error != std::errc{} || end != text.data() + text.size()) {
        throw std::invalid_argument{ "Rates must be packets per second, with zero for unpaced" };
    }
    return rate;
}

long long percentile(const std::vector<std::chrono::nanoseconds>& sorted, const std::size_t permille)
{
    const auto count{ sorted.size() };
    const auto rank{ count / 1000 * permille + (count % 1000 * permille + 999) / 1000 };
    return rank == 0 ? 0 : sorted[rank - 1].count();
}

} // namespace

int main(const int argc, char* argv[])
{
    if (argc < 4) {
        std::cerr << "Usage: itch_mold_load <capture> <symbol> <packets/s ...> [--latency] [--burst N]\n";
        return 1;
    }
    try {
        std::ifstream input{ argv[1], std::ios::binary };
        if (!input) {
            throw std::runtime_error{ "Could not open load capture" };
        }
        bool latency{};
        unsigned burst{ 1 };
        std::vector<unsigned> rates;
        for (int index{ 3 }; index < argc; ++index) {
            const std::string_view token{ argv[index] };
            if (token == "--latency") {
                latency = true;
            } else if (token == "--burst" && index + 1 < argc) {
                burst = parse_rate(argv[++index]);
            } else {
                rates.push_back(parse_rate(token));
            }
        }
        if (rates.empty() || burst == 0) {
            throw std::invalid_argument{ "Supply one or more rates and a positive burst size" };
        }
        std::size_t messages{};
        const auto capture{ capture_prefix(input, messages, latency) };
        const std::string_view symbol{ argv[2] };
        std::istringstream file{ capture };
        const auto reference{ itch::replay_symbol(file, symbol) };
        const auto session{ itch::make_mold_udp64_session("LOAD") };
        double highest{};
        std::cout << "target_packets_s,burst_packets,achieved_messages_s,messages,recovered,request_count,buffer_bytes,kernel_drops,"
            "book_parity,loss_free,quote_samples,p50_ns,p99_ns,p999_ns\n";
        for (const auto rate : rates) {
            itch::MulticastEndpoint endpoint{ "239.255.42.99", 0, "127.0.0.1" };
            itch::MoldUdp64Receiver receiver{ endpoint, std::chrono::seconds{ 3 }, 8 * 1024 * 1024 };
            endpoint.port = receiver.port();
            itch::MoldUdp64Sender sender{ endpoint, 0 };
            receiver.recover_from({ "127.0.0.1", *sender.request_port() });
            std::istringstream outgoing{ capture };
            std::stop_source stop;
            const auto start{ std::chrono::steady_clock::now() };
            auto transmission{ std::async(std::launch::async, [&] {
                sender.send(outgoing, session, {
                    .stop_after_session = stop.get_token(), .packets_per_second = rate, .burst_packets = burst
                });
            }) };
            itch::ReplayDiagnostics diagnostics;
            bool parity{};
            std::exception_ptr failure;
            std::vector<std::chrono::nanoseconds> quote_samples;
            if (latency) {
                quote_samples.reserve(messages);
            }
            try {
                const auto actual{ latency
                    ? itch::replay_mold_udp64_live(receiver, symbol, session, {
                          .status = {}, .quote = [&](const itch::LiveQuote& quote) { quote_samples.push_back(quote.packet_to_quote); }
                      }, &diagnostics)
                    : itch::replay_mold_udp64(receiver, symbol, session, &diagnostics) };
                parity = actual.best(itch::Side::BID) == reference.best(itch::Side::BID) &&
                    actual.best(itch::Side::ASK) == reference.best(itch::Side::ASK) &&
                    actual.unknown_order_references() == reference.unknown_order_references();
            } catch (...) {
                failure = std::current_exception();
            }
            const std::chrono::duration<double> elapsed{ std::chrono::steady_clock::now() - start };
            stop.request_stop();
            transmission.get();
            const auto stats{ receiver.multicast_stats() };
            const auto clean{ parity && diagnostics.mold_recovery.requests_sent == 0 && stats.kernel_drops.value_or(0) == 0 };
            const auto achieved{ parity ? static_cast<double>(messages) / elapsed.count() : 0.0 };
            if (clean) {
                highest = std::max(highest, achieved);
            }
            std::ranges::sort(quote_samples);
            std::cout << std::format("{},{},{:.0f},{},{},{},{},{},{},{},{},{},{},{}\n", rate, burst, achieved, messages,
                diagnostics.mold_recovery.messages_recovered, diagnostics.mold_recovery.requests_sent, stats.granted_receive_bytes,
                stats.kernel_drops ? std::to_string(*stats.kernel_drops) : "unavailable", parity, clean, quote_samples.size(),
                percentile(quote_samples, 500), percentile(quote_samples, 990), percentile(quote_samples, 999)) << std::flush;
            if (latency && quote_samples.empty()) {
                std::cerr << "No quote updates measured for the selected symbol\n";
            }
            if (failure) {
                try {
                    std::rethrow_exception(failure);
                } catch (const std::exception& error) {
                    std::cerr << std::format("Rate {} failed: {}\n", rate, error.what());
                }
            }
        }
        std::cerr << std::format("Highest tested loss-free rate: {:.0f} messages/s\n", highest);
        return highest > 0 ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
