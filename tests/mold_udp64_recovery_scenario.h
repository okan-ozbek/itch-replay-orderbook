#ifndef ITCH_REPLAY_ORDERBOOK_MOLD_UDP64_RECOVERY_SCENARIO_H
#define ITCH_REPLAY_ORDERBOOK_MOLD_UDP64_RECOVERY_SCENARIO_H

#include "multicast_relay.h"

#include <array>
#include <chrono>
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

#include <itch/replay/replay.h>

namespace itch::test {

inline std::string make_mold_recovery_capture(const char* fixture_path)
{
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
    constexpr std::size_t packet_blocks_capacity{ 1'400 - mold_udp64_header_size };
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
    append_packet({ frames[3] });
    append_packet({ frames[5] });
    append_packet({ frames[4] });
    append_packet({ second_add });
    append_packet({ second_execution });
    return capture;
}

inline std::chrono::nanoseconds run_mold_recovery_scenario(const std::string& capture)
{
    std::istringstream file{ capture };
    ReplayDiagnostics file_diagnostics;
    auto file_result{ replay_symbol(file, "ALPHA", {}, FrameReader::BLOCK, Orderbook{}, &file_diagnostics) };

    MulticastEndpoint downstream{ "239.255.42.99", 0, "127.0.0.1" };
    MoldUdp64Receiver receiver{ downstream, std::chrono::seconds{ 3 } };
    downstream.port = receiver.port();

    constexpr auto upstream_group{ "239.255.42.98" };
    const MulticastRelay relay{ upstream_group, downstream };
    MoldUdp64Sender sender{ { upstream_group, relay.upstream_port(), "127.0.0.1" }, 0 };
    receiver.recover_from({ "127.0.0.1", *sender.request_port() });

    std::istringstream outgoing{ capture };
    const auto session{ make_mold_udp64_session("TEST") };
    std::stop_source stop;
    auto sending{ std::async(std::launch::async, [&] {
        sender.send(outgoing, session, { .stop_after_session = stop.get_token() });
    }) };

    const auto heartbeat{ relay.receive() };
    if (decode_mold_udp64_packet(heartbeat).count != 0) {
        throw std::runtime_error{ "Expected the sender's opening heartbeat" };
    }
    std::array<std::vector<std::byte>, 6> packets;
    std::array<std::uint16_t, 6> counts{};
    std::uint64_t next_sequence{ 1 };
    for (std::size_t index{}; index < packets.size(); ++index) {
        packets[index] = relay.receive();
        const auto packet{ decode_mold_udp64_packet(packets[index]) };
        if (packet.count == 0 || packet.count == mold_udp64_end_of_session || packet.sequence != next_sequence) {
            throw std::runtime_error{ "Expected six in-order data packets upstream of the relay" };
        }
        counts[index] = packet.count;
        next_sequence += packet.count;
    }
    const auto end_marker{ relay.receive() };
    const auto end{ decode_mold_udp64_packet(end_marker) };
    if (end.count != mold_udp64_end_of_session || end.sequence != next_sequence) {
        throw std::runtime_error{ "Expected End of Session after the sixth data packet" };
    }

    // Drop packets 2–4 and deliver packet 6 (execution) before packet 5 (add).
    relay.forward(heartbeat);
    relay.forward(packets[0]);
    relay.forward(packets[5]);
    relay.forward(packets[4]);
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
    const auto dropped_messages{ static_cast<std::size_t>(counts[1]) + counts[2] + counts[3] };
    // A re-request can also pick up packet 5 before its multicast copy is read.
    if (recovery.requests_sent < 3 || recovery.messages_recovered < dropped_messages ||
        recovery.messages_recovered > dropped_messages + counts[4] || !recovery.last_recovery_latency) {
        throw std::runtime_error{ "Expected timed unicast recovery of the dropped packets" };
    }
    return *recovery.last_recovery_latency;
}

} // namespace itch::test

#endif // ITCH_REPLAY_ORDERBOOK_MOLD_UDP64_RECOVERY_SCENARIO_H
