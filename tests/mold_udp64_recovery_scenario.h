#ifndef ITCH_REPLAY_ORDERBOOK_MOLD_UDP64_RECOVERY_SCENARIO_H
#define ITCH_REPLAY_ORDERBOOK_MOLD_UDP64_RECOVERY_SCENARIO_H

#include "multicast_relay.h"

#include <array>
#include <chrono>
#include <format>
#include <fstream>
#include <future>
#include <initializer_list>
#include <iterator>
#include <span>
#include <sstream>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>

#include <itch/replay/replay.h>

namespace itch::test {

inline constexpr std::array<std::size_t, 3> default_mold_recovery_bursts{ 1, 3, 8 };

struct MoldRecoveryScenario
{
    std::size_t burst_packets;
    std::size_t queued_packets;
    std::string capture;
};

struct MoldRecoveryTrial
{
    std::chrono::nanoseconds latency;
    std::size_t requests_sent;
    MoldUdp64RecoveryProfile receiver;
    MoldUdp64StorageProfile sender;
};

inline MoldRecoveryScenario make_mold_recovery_scenario(
    const char* fixture_path, const std::size_t burst_packets, const std::size_t queued_packets = 0
)
{
    constexpr std::size_t packet_blocks_capacity{ MoldUdp64Sender::packet_size_limit - mold_udp64_header_size };
    // Keep room for the packet before the gap and both reordered packets.
    constexpr std::size_t max_burst{ MoldUdp64Sender::replay_cache_capacity / packet_blocks_capacity - 3 };
    if (burst_packets == 0 || queued_packets > max_burst || burst_packets > max_burst - queued_packets) {
        throw std::invalid_argument{
            std::format("Burst must be positive and the burst plus queued packets must fit within {} packets", max_burst)
        };
    }

    std::ifstream fixture{ fixture_path, std::ios::binary };
    if (!fixture) {
        throw std::runtime_error{ std::string{ "Could not open ITCH fixture " } + fixture_path };
    }

    const std::string fixture_bytes{ std::istreambuf_iterator<char>{ fixture }, std::istreambuf_iterator<char>{} };
    const auto bytes{ std::as_bytes(std::span{ fixture_bytes }) };
    constexpr std::array types{ 'S', 'R', 'R', 'A', 'F', 'C' };
    constexpr std::array<std::size_t, types.size()> lengths{ 12, 39, 39, 36, 40, 36 };
    std::array<std::string_view, types.size()> frames;
    std::size_t offset{};
    for (std::size_t index{}; index < frames.size(); ++index) {
        const auto start{ offset };
        const auto payload{ read_frame(bytes, offset) };
        if (payload.size() != lengths[index] || payload.front() != static_cast<std::byte>(types[index])) {
            throw std::runtime_error{ "Expected the multi-symbol.itch recovery fixture" };
        }
        frames[index] = std::string_view{ fixture_bytes }.substr(start, offset - start);
    }
    if (offset != fixture_bytes.size()) {
        throw std::runtime_error{ "Unexpected trailing frames in the recovery fixture" };
    }

    // Give the reordered add and execution their own order reference and price level.
    constexpr std::size_t order_reference_last_byte{ 2 + 11 + 7 };
    constexpr std::size_t match_number_last_byte{ 2 + 23 + 7 };
    std::string second_add{ frames[3] };
    std::string second_execution{ frames[5] };
    second_add[order_reference_last_byte] = second_execution[order_reference_last_byte] = '\x67';
    second_add.back() = static_cast<char>(0xdb); // 999899
    second_execution[match_number_last_byte] = '\x4f';

    constexpr std::array<char, 14> system_event{ 0, 12, 'S', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 'O' };
    std::string capture;
    const auto append_packet = [&](const std::initializer_list<std::string_view> packet_frames) {
        const auto start{ capture.size() };
        for (const auto frame : packet_frames) {
            capture.append(frame);
        }
        while (capture.size() - start + system_event.size() <= packet_blocks_capacity) {
            capture.append(system_event.data(), system_event.size());
        }
    };
    append_packet({ frames[0], frames[1], frames[2] });
    append_packet({ frames[3], frames[5], frames[4] });
    for (std::size_t dropped{ 1 }; dropped < burst_packets; ++dropped) {
        append_packet({});
    }
    append_packet({ second_add });
    append_packet({ second_execution });
    for (std::size_t index{}; index < queued_packets; ++index) {
        append_packet({});
    }
    return { burst_packets, queued_packets, std::move(capture) };
}

inline MoldRecoveryTrial run_mold_recovery_scenario(
    const MoldRecoveryScenario& scenario, const std::size_t request_window = 1,
    const MoldUdp64PacketStorage storage = MoldUdp64PacketStorage::HEAP, const std::size_t unanswered_request = 0,
    const bool multi_reply = false
)
{
    std::istringstream file{ scenario.capture };
    ReplayDiagnostics file_diagnostics;
    auto file_result{ replay_symbol(file, "ALPHA", {}, FrameReader::BLOCK, Orderbook{}, &file_diagnostics) };

    MulticastEndpoint downstream{ "239.255.42.99", 0, "127.0.0.1" };
    MoldUdp64Receiver receiver{ downstream, std::chrono::seconds{ 3 } };
    downstream.port = receiver.port();

    constexpr auto upstream_group{ "239.255.42.98" };
    const MulticastRelay relay{ upstream_group, downstream };
    MoldUdp64Sender sender{ { upstream_group, relay.upstream_port(), "127.0.0.1" }, 0 };
    MoldUdp64RecoveryProfile receiver_profile;
    MoldUdp64StorageProfile sender_profile;
    receiver.recover_from(
        { "127.0.0.1", *sender.request_port() },
        { .request_window = request_window, .storage = storage, .profile = &receiver_profile, .multi_reply = multi_reply }
    );

    std::istringstream outgoing{ scenario.capture };
    const auto session{ make_mold_udp64_session("TEST") };
    std::stop_source stop;
    auto sending{ std::async(std::launch::async, [&] {
        // Pace larger captures while the relay stages them, before recovery timing begins.
        const auto delay{ std::chrono::microseconds{ scenario.burst_packets + scenario.queued_packets > 32 ? 50 : 0 } };
        sender.send(outgoing, session, {
            .packet_delay = delay, .stop_after_session = stop.get_token(), .storage = storage, .storage_profile = &sender_profile,
            .unanswered_request = unanswered_request, .reply_packets = multi_reply ? 16u : 1u
        });
    }) };

    const auto heartbeat{ relay.receive() };
    if (decode_mold_udp64_packet(heartbeat).count != 0) {
        throw std::runtime_error{ "Expected the sender's opening heartbeat" };
    }
    std::uint64_t next_sequence{ 1 };
    const auto receive_data = [&] {
        auto datagram{ relay.receive() };
        const auto packet{ decode_mold_udp64_packet(datagram) };
        if (packet.count == 0 || packet.count == mold_udp64_end_of_session || packet.sequence != next_sequence) {
            throw std::runtime_error{ "Expected in-order data packets upstream of the relay" };
        }
        next_sequence += packet.count;
        return datagram;
    };
    const auto before_gap{ receive_data() };
    const auto first_missing{ next_sequence };
    std::size_t dropped_bytes{};
    for (std::size_t index{}; index < scenario.burst_packets; ++index) {
        dropped_bytes += receive_data().size() - mold_udp64_header_size;
    }
    const auto dropped_messages{ next_sequence - first_missing };
    const auto add_packet{ receive_data() };
    const auto reordered_messages{ next_sequence - first_missing - dropped_messages };
    const auto execute_packet{ receive_data() };
    std::vector<std::vector<std::byte>> queued;
    queued.reserve(scenario.queued_packets);
    for (std::size_t index{}; index < scenario.queued_packets; ++index) {
        queued.push_back(receive_data());
    }
    const auto end_marker{ relay.receive() };
    const auto end{ decode_mold_udp64_packet(end_marker) };
    if (end.count != mold_udp64_end_of_session || end.sequence != next_sequence) {
        throw std::runtime_error{ "Expected End of Session after the reordered pair" };
    }

    // Deliver the execution before the add it depends on.
    relay.forward(heartbeat);
    relay.forward(before_gap);
    relay.forward(execute_packet);
    relay.forward(add_packet);
    for (const auto& packet : queued) {
        relay.forward(packet);
    }
    relay.forward(end_marker);

    ReplayDiagnostics diagnostics;
    auto actual{ replay_mold_udp64(receiver, "ALPHA", session, &diagnostics) };
    stop.request_stop();
    sending.get();

    for (const auto side : { Side::BID, Side::ASK }) {
        if (actual.best(side) != file_result.book.best(side)) {
            throw std::runtime_error{ "Recovered best quote differs from file replay" };
        }
    }
    for (const auto price : { Price{ 999900 }, Price{ 999899 } }) {
        const auto expected_orders{ file_result.book.find(price) };
        const auto actual_orders{ actual.find(price) };
        if (expected_orders.size() != 1 || actual_orders.size() != 1) {
            throw std::runtime_error{ "Expected one resting order at each tested price level" };
        }
        const auto& expected{ expected_orders.front() };
        const auto& recovered{ actual_orders.front() };
        if (recovered.id != expected.id || recovered.quantity != expected.quantity ||
            recovered.price != expected.price || recovered.side != expected.side) {
            throw std::runtime_error{ "Recovered resting order differs from file replay" };
        }
    }
    if (diagnostics.unknown_order_references != file_diagnostics.unknown_order_references ||
        !diagnostics.mold_end_of_session_seen) {
        throw std::runtime_error{ "Unexpected diagnostics after recovery replay" };
    }

    const auto& recovery{ diagnostics.mold_recovery };
    constexpr auto capacity{ MoldUdp64Sender::packet_size_limit - mold_udp64_header_size };
    const auto minimum_requests{ multi_reply ? 1 : (dropped_bytes + capacity - 1) / capacity };
    // A re-request can also pick up the add before its multicast copy is read.
    if (recovery.requests_sent < minimum_requests || recovery.messages_recovered < dropped_messages ||
        recovery.messages_recovered > dropped_messages + reordered_messages ||
        !recovery.last_recovery_latency || recovery.last_recovery_latency->count() <= 0) {
        throw std::runtime_error{ "Expected timed unicast recovery of the dropped packets" };
    }
    return { *recovery.last_recovery_latency, recovery.requests_sent, receiver_profile, sender_profile };
}

} // namespace itch::test

#endif // ITCH_REPLAY_ORDERBOOK_MOLD_UDP64_RECOVERY_SCENARIO_H
