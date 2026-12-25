#include "multicast_relay.h"

#include <array>
#include <chrono>
#include <fstream>
#include <future>
#include <initializer_list>
#include <iterator>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include <itch/feed/mold_udp64.h>
#include <itch/replay/replay.h>

namespace {

constexpr std::array mold_header{
    std::byte{ 'T' }, std::byte{ 'E' }, std::byte{ 'S' }, std::byte{ 'T' }, std::byte{ ' ' },
    std::byte{ ' ' }, std::byte{ ' ' }, std::byte{ ' ' }, std::byte{ ' ' }, std::byte{ ' ' },
    std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 }, std::byte{ 4 },
    std::byte{ 5 }, std::byte{ 6 }, std::byte{ 7 }, std::byte{ 8 },
    std::byte{ 0 }, std::byte{ 0 }
};

} // namespace

TEST_CASE("MoldUDP64 decodes the wire header and individual message blocks", "[MoldUDP64]")
{
    std::vector datagram(mold_header.begin(), mold_header.end());
    datagram[19] = std::byte{ 2 };
    datagram.insert(datagram.end(), { std::byte{ 0 }, std::byte{ 1 }, std::byte{ 'S' }, std::byte{ 0 }, std::byte{ 0 } });

    const auto packet{ itch::decode_mold_udp64_packet(datagram) };
    CHECK(packet.session == itch::make_mold_udp64_session("TEST"));
    CHECK(packet.sequence == 0x0102030405060708ULL);
    CHECK(packet.count == 2);

    std::size_t offset{};
    const auto first{ itch::read_frame(packet.message_blocks, offset) };
    REQUIRE(first.size() == 1);
    CHECK(first.front() == std::byte{ 'S' });
    CHECK(itch::read_frame(packet.message_blocks, offset).empty());
    CHECK(offset == packet.message_blocks.size());
}

TEST_CASE("MoldUDP64 rejects incomplete and overlong datagrams", "[MoldUDP64]")
{
    std::vector datagram(mold_header.begin(), mold_header.end());
    CHECK_THROWS_WITH(itch::decode_mold_udp64_packet(itch::ByteBuffer{ datagram }.first(19)), "Incomplete MoldUDP64 packet header");

    datagram[19] = std::byte{ 1 };
    CHECK_THROWS_WITH(itch::decode_mold_udp64_packet(datagram), "Incomplete frame length");
    datagram.insert(datagram.end(), { std::byte{ 0 }, std::byte{ 2 }, std::byte{ 'S' } });
    CHECK_THROWS_WITH(itch::decode_mold_udp64_packet(datagram), "Incomplete frame payload");

    datagram[19] = std::byte{ 0 };
    CHECK_THROWS_WITH(itch::decode_mold_udp64_packet(datagram), "Unexpected bytes after MoldUDP64 message blocks");
    datagram[18] = datagram[19] = std::byte{ 0xff };
    CHECK_THROWS_WITH(itch::decode_mold_udp64_packet(datagram), "Unexpected bytes after MoldUDP64 message blocks");
    datagram.resize(mold_header.size());
    CHECK(itch::decode_mold_udp64_packet(datagram).count == itch::mold_udp64_end_of_session);
}

TEST_CASE("MoldUDP64 re-request uses a header-only packet in network byte order", "[MoldUDP64]")
{
    auto expected{ mold_header };
    expected[18] = std::byte{ 0x12 };
    expected[19] = std::byte{ 0x34 };
    const itch::MoldUdp64Request request{ itch::make_mold_udp64_session("TEST"), 0x0102030405060708ULL, 0x1234 };
    CHECK(itch::encode_mold_udp64_request(request) == expected);

    const auto decoded{ itch::decode_mold_udp64_request(expected) };
    REQUIRE(decoded);
    CHECK(decoded->session == request.session);
    CHECK(decoded->sequence == request.sequence);
    CHECK(decoded->count == request.count);
    CHECK_FALSE(itch::decode_mold_udp64_request(mold_header));
    CHECK_FALSE(itch::decode_mold_udp64_request(itch::ByteBuffer{ expected }.first(19)));
    std::vector oversized(expected.begin(), expected.end());
    oversized.push_back(std::byte{ 0 });
    CHECK_FALSE(itch::decode_mold_udp64_request(oversized));
}

TEST_CASE("Multicast replay matches file replay across MoldUDP64 packets", "[MoldUDP64][Multicast]")
{
    std::ifstream fixture{ "fixtures/multi-symbol.itch", std::ios::binary };
    REQUIRE(fixture.is_open());
    // Pad with ITCH System Events to force the sender to flush several datagrams.
    std::string capture;
    std::array<char, 14> system_event{ 0, 12, 'S' };
    system_event.back() = 'O';
    for (int index{}; index < 250; ++index) {
        capture.append(system_event.data(), system_event.size());
    }
    capture.append(std::istreambuf_iterator<char>{ fixture }, std::istreambuf_iterator<char>{});
    system_event.back() = 'C';
    capture.append(system_event.data(), system_event.size());
    capture.append(2, '\0');

    std::istringstream file{ capture };
    itch::ReplayDiagnostics file_diagnostics;
    const auto file_result{ itch::replay_symbol(file, "ALPHA", {}, itch::FrameReader::BLOCK, itch::Orderbook{}, &file_diagnostics) };

    itch::MulticastEndpoint endpoint{ "239.255.42.99", 0, "127.0.0.1" };
    itch::MoldUdp64Receiver receiver{ endpoint, std::chrono::seconds{ 3 } };
    endpoint.port = receiver.port();

    std::istringstream outgoing{ capture };
    const auto session{ itch::make_mold_udp64_session("TEST") };
    itch::send_mold_udp64(outgoing, endpoint, session);

    itch::ReplayDiagnostics diagnostics;
    const auto actual{ itch::replay_mold_udp64(receiver, "ALPHA", session, &diagnostics) };
    CHECK(actual.best(itch::Side::BID) == file_result.book.best(itch::Side::BID));
    CHECK(actual.best(itch::Side::ASK) == file_result.book.best(itch::Side::ASK));
    CHECK(diagnostics.unknown_order_references == file_diagnostics.unknown_order_references);
    CHECK(diagnostics.itch_end_of_messages_seen);
    CHECK(diagnostics.mold_end_of_session_seen);
    CHECK_FALSE(diagnostics.session_end_marker_seen);
}

TEST_CASE("MoldUDP64 recovers a dropped packet and matches file replay", "[MoldUDP64][Multicast]")
{
    std::ifstream fixture{ "fixtures/multi-symbol.itch", std::ios::binary };
    REQUIRE(fixture.is_open());
    const std::string fixture_bytes{ std::istreambuf_iterator<char>{ fixture }, std::istreambuf_iterator<char>{} };
    std::string capture{ fixture_bytes };
    std::size_t drop_packet{ 1 };

    SECTION("A later data packet reveals the gap")
    {
        std::array<char, 14> system_event{ 0, 12, 'S' };
        system_event.back() = 'O';
        capture.clear();
        const auto append_system_events = [&](const int count) {
            for (int index{}; index < count; ++index) {
                capture.append(system_event.data(), system_event.size());
            }
        };
        // Packet 2 has the add. Packet 3 has the final execution that depends on it.
        constexpr std::size_t execution_frame_size{ 38 };
        REQUIRE(fixture_bytes.size() > execution_frame_size);
        const auto execution_offset{ fixture_bytes.size() - execution_frame_size };
        append_system_events(98);
        capture.append(fixture_bytes, 0, execution_offset);
        append_system_events(84);
        capture.append(fixture_bytes, execution_offset);
        drop_packet = 2;
    }

    SECTION("End of Session reveals the gap") {}

    std::istringstream file{ capture };
    itch::ReplayDiagnostics file_diagnostics;
    const auto file_result{ itch::replay_symbol(file, "ALPHA", {}, itch::FrameReader::BLOCK, itch::Orderbook{}, &file_diagnostics) };

    itch::MulticastEndpoint endpoint{ "239.255.42.99", 0, "127.0.0.1" };
    itch::MoldUdp64Receiver receiver{ endpoint, std::chrono::seconds{ 3 } };
    endpoint.port = receiver.port();
    itch::MoldUdp64Sender sender{ endpoint, 0 };
    receiver.recover_from({ "127.0.0.1", *sender.request_port() });

    std::istringstream outgoing{ capture };
    const auto session{ itch::make_mold_udp64_session("TEST") };
    auto sending{ std::async(std::launch::async, [&] {
        sender.send(outgoing, session, { .drop_packet = drop_packet });
    }) };

    itch::ReplayDiagnostics diagnostics;
    const auto actual{ itch::replay_mold_udp64(receiver, "ALPHA", session, &diagnostics) };
    sending.get();
    CHECK(actual.best(itch::Side::BID) == file_result.book.best(itch::Side::BID));
    CHECK(actual.best(itch::Side::ASK) == file_result.book.best(itch::Side::ASK));
    CHECK(diagnostics.unknown_order_references == file_diagnostics.unknown_order_references);
    CHECK(diagnostics.mold_end_of_session_seen);
    CHECK(diagnostics.mold_recovery.requests_sent > 0);
    CHECK(diagnostics.mold_recovery.messages_recovered == (drop_packet == 1 ? 6 : 89));
}

TEST_CASE("MoldUDP64 fails replay when an advertised gap cannot be recovered", "[MoldUDP64][Multicast]")
{
    itch::MulticastEndpoint endpoint{ "239.255.42.99", 0, "127.0.0.1" };
    itch::MoldUdp64Receiver receiver{ endpoint, std::chrono::milliseconds{ 350 } };
    endpoint.port = receiver.port();

    // Leave the request socket bound without servicing requests, while a second sender emits End of Session.
    const itch::MoldUdp64Sender unavailable_cache{ endpoint, 0 };
    receiver.recover_from({ "127.0.0.1", *unavailable_cache.request_port() });
    std::ifstream outgoing{ "fixtures/multi-symbol.itch", std::ios::binary };
    REQUIRE(outgoing.is_open());
    const auto session{ itch::make_mold_udp64_session("TEST") };
    itch::MoldUdp64Sender{ endpoint }.send(outgoing, session, { .drop_packet = 1 });

    CHECK_THROWS_WITH(itch::replay_mold_udp64(receiver, "ALPHA", session), "Timed out recovering MoldUDP64 sequence 1");
}

TEST_CASE("MoldUDP64 recovers consecutive packet loss followed by reordered delivery", "[MoldUDP64][Multicast]")
{
    std::ifstream fixture{ "fixtures/multi-symbol.itch", std::ios::binary };
    REQUIRE(fixture.is_open());
    const std::string fixture_bytes{ std::istreambuf_iterator<char>{ fixture }, std::istreambuf_iterator<char>{} };
    const auto bytes{ std::as_bytes(std::span{ fixture_bytes }) };
    std::array<std::string_view, 6> frames;
    std::size_t offset{};
    for (auto& frame : frames) {
        const auto start{ offset };
        itch::read_frame(bytes, offset);
        frame = std::string_view{ fixture_bytes }.substr(start, offset - start);
    }
    REQUIRE(offset == fixture_bytes.size());

    // Give the reordered add and execution their own order reference and price level.
    constexpr std::size_t order_reference_last_byte{ 2 + 11 + 7 };
    constexpr std::size_t match_number_last_byte{ 2 + 23 + 7 };
    std::string second_add{ frames[3] };
    std::string second_execution{ frames[5] };
    second_add[order_reference_last_byte] = second_execution[order_reference_last_byte] = '\x67';
    second_add.back() = static_cast<char>(0xdb); // 999899
    second_execution[match_number_last_byte] = '\x4f';

    constexpr std::array<char, 14> system_event{ 0, 12, 'S', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 'O' };
    constexpr std::size_t packet_blocks_capacity{ 1'400 - itch::mold_udp64_header_size };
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

    std::istringstream file{ capture };
    itch::ReplayDiagnostics file_diagnostics;
    auto file_result{ itch::replay_symbol(file, "ALPHA", {}, itch::FrameReader::BLOCK, itch::Orderbook{}, &file_diagnostics) };

    itch::MulticastEndpoint downstream{ "239.255.42.99", 0, "127.0.0.1" };
    itch::MoldUdp64Receiver receiver{ downstream, std::chrono::seconds{ 3 } };
    downstream.port = receiver.port();

    constexpr auto upstream_group{ "239.255.42.98" };
    const itch::test::MulticastRelay relay{ upstream_group, downstream };
    itch::MoldUdp64Sender sender{ { upstream_group, relay.upstream_port(), "127.0.0.1" }, 0 };
    receiver.recover_from({ "127.0.0.1", *sender.request_port() });

    std::istringstream outgoing{ capture };
    const auto session{ itch::make_mold_udp64_session("TEST") };
    auto sending{ std::async(std::launch::async, [&] { sender.send(outgoing, session); }) };

    const auto heartbeat{ relay.receive() };
    REQUIRE(itch::decode_mold_udp64_packet(heartbeat).count == 0);
    std::array<std::vector<std::byte>, 6> packets;
    std::array<std::uint16_t, 6> counts{};
    std::uint64_t next_sequence{ 1 };
    for (std::size_t index{}; index < packets.size(); ++index) {
        packets[index] = relay.receive();
        const auto packet{ itch::decode_mold_udp64_packet(packets[index]) };
        REQUIRE(packet.count > 0);
        REQUIRE(packet.count < itch::mold_udp64_end_of_session);
        REQUIRE(packet.sequence == next_sequence);
        counts[index] = packet.count;
        next_sequence += packet.count;
    }
    const auto end_marker{ relay.receive() };
    const auto end{ itch::decode_mold_udp64_packet(end_marker) };
    REQUIRE(end.count == itch::mold_udp64_end_of_session);
    REQUIRE(end.sequence == next_sequence);

    // Drop packets 2–4 and deliver packet 6 (execution) before packet 5 (add).
    relay.forward(heartbeat);
    relay.forward(packets[0]);
    relay.forward(packets[5]);
    relay.forward(packets[4]);
    relay.forward(end_marker);

    itch::ReplayDiagnostics diagnostics;
    auto actual{ itch::replay_mold_udp64(receiver, "ALPHA", session, &diagnostics) };
    sending.get();
    CHECK(actual.best(itch::Side::BID) == file_result.book.best(itch::Side::BID));
    CHECK(actual.best(itch::Side::ASK) == file_result.book.best(itch::Side::ASK));
    for (const auto price : { itch::Price{ 999900 }, itch::Price{ 999899 } }) {
        CAPTURE(price.units);
        const auto expected_orders{ file_result.book.find(price) };
        const auto actual_orders{ actual.find(price) };
        REQUIRE(expected_orders.size() == 1);
        REQUIRE(actual_orders.size() == expected_orders.size());
        CHECK(actual_orders.front().id == expected_orders.front().id);
        CHECK(actual_orders.front().quantity == expected_orders.front().quantity);
        CHECK(actual_orders.front().price == expected_orders.front().price);
        CHECK(actual_orders.front().side == expected_orders.front().side);
    }
    CHECK(diagnostics.unknown_order_references == file_diagnostics.unknown_order_references);
    CHECK(diagnostics.mold_end_of_session_seen);
    CHECK(diagnostics.mold_recovery.requests_sent >= 3);
    const auto dropped_messages{ static_cast<std::size_t>(counts[1]) + counts[2] + counts[3] };
    CHECK(diagnostics.mold_recovery.messages_recovered >= dropped_messages);
    // A re-request can also pick up packet 5 before its multicast copy is read.
    CHECK(diagnostics.mold_recovery.messages_recovered <= dropped_messages + counts[4]);
}
