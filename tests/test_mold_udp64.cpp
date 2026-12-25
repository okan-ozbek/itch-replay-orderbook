#include "mold_udp64_recovery_scenario.h"
#include "../src/feed/mold_udp64_packet_ring.h"
#include "../src/replay/spsc_queue.h"

#include <array>
#include <chrono>
#include <fstream>
#include <future>
#include <iterator>
#include <sstream>
#include <string>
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
    CHECK_FALSE(diagnostics.mold_recovery.last_recovery_latency);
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

    CHECK_THROWS_AS(itch::replay_mold_udp64(receiver, "ALPHA", session), itch::MoldUdp64GapError);
}

TEST_CASE("MoldUDP64 recovers consecutive packet loss followed by reordered delivery", "[MoldUDP64][Multicast]")
{
    for (const auto burst : itch::test::default_mold_recovery_bursts) {
        CAPTURE(burst);
        const auto scenario{ itch::test::make_mold_recovery_scenario("fixtures/multi-symbol.itch", burst) };
        const auto trial{ itch::test::run_mold_recovery_scenario(scenario) };
        CHECK(trial.latency > std::chrono::nanoseconds::zero());
        CHECK(trial.receiver.matched_replies >= burst);
    }
}

TEST_CASE("MoldUDP64 recovers overlapping traffic with a request window and packet ring", "[MoldUDP64][Multicast]")
{
    const auto scenario{ itch::test::make_mold_recovery_scenario("fixtures/multi-symbol.itch", 8, 24) };
    const auto trial{ itch::test::run_mold_recovery_scenario(scenario, 4, itch::MoldUdp64PacketStorage::RING) };
    CHECK(trial.receiver.peak_requests_in_flight == 4);
    CHECK(trial.sender.heap_allocations == trial.sender.packets_stored);
    CHECK(trial.receiver.pending_packets.heap_allocations == trial.receiver.pending_packets.packets_stored);
}

TEST_CASE("MoldUDP64 retries an unanswered range while later replies are in flight", "[MoldUDP64][Multicast]")
{
    const auto scenario{ itch::test::make_mold_recovery_scenario("fixtures/multi-symbol.itch", 8) };
    const auto trial{ itch::test::run_mold_recovery_scenario(scenario, 4, itch::MoldUdp64PacketStorage::RING, 1) };
    CHECK(trial.receiver.peak_requests_in_flight == 4);
    CHECK(trial.receiver.retries_sent > 0);
}

TEST_CASE("MoldUDP64 packet ring recycles released slots without overwriting live packets", "[MoldUDP64]")
{
    using itch::detail::PacketRing;
    constexpr auto capacity{ itch::detail::packet_blocks_capacity };
    PacketRing ring{ 2 * capacity };
    constexpr std::array first{ std::byte{ 1 } };
    constexpr std::array second{ std::byte{ 2 } };
    const auto left{ ring.acquire(first.size()) };
    const auto right{ ring.acquire(second.size()) };
    REQUIRE(left != PacketRing::no_slot);
    REQUIRE(right != PacketRing::no_slot);
    REQUIRE(left != right);
    ring.store(left, first);
    const auto live{ ring.store(right, second) };
    CHECK(ring.acquire(first.size()) == PacketRing::no_slot);

    for (int wrap{}; wrap < 4; ++wrap) {
        ring.release(left);
        REQUIRE(ring.acquire(capacity + 1) == PacketRing::no_slot);
        const auto reused{ ring.acquire(first.size()) };
        REQUIRE(reused == left);
        CHECK(ring.store(reused, first).front() == first.front());
        CHECK(live.front() == second.front());
    }
}

TEST_CASE("MoldUDP64 can recover eight datagrams with one multi-reply request", "[MoldUDP64][live]")
{
    const auto scenario{ itch::test::make_mold_recovery_scenario("fixtures/multi-symbol.itch", 8) };
    const auto trial{ itch::test::run_mold_recovery_scenario(scenario, 1, itch::MoldUdp64PacketStorage::HEAP, 0, true) };
    CHECK(trial.requests_sent == 1);
}

TEST_CASE("SPSC queue transfers and drains messages through repeated wraps", "[SPSC]")
{
    itch::detail::SpscQueue<std::size_t, 4> queue;
    constexpr std::size_t messages{ 15'000 };
    std::jthread producer{ [&] {
        for (std::size_t index{}; index < messages; ++index) {
            std::size_t item{ index };
            if (!queue.push(std::move(item))) {
                return;
            }
        }
        queue.close();
    } };
    bool ordered{ true };
    std::size_t count{};
    while (const auto item = queue.pop()) {
        ordered = (*item == count) && ordered;
        ++count;
    }
    CHECK(ordered);
    CHECK(count == messages);
}

TEST_CASE("MoldUDP64 live book publishes its recovery after applying missing orders", "[MoldUDP64][live]")
{
    itch::MulticastEndpoint endpoint{ "239.255.42.99", 0, "127.0.0.1" };
    itch::MoldUdp64Receiver receiver{ endpoint, std::chrono::seconds{ 3 }, 256 * 1024 };
    endpoint.port = receiver.port();
    itch::MoldUdp64Sender sender{ endpoint, 0 };
    receiver.recover_from({ "127.0.0.1", *sender.request_port() });
    const auto session{ itch::make_mold_udp64_session("TEST") };
    std::stop_source stop;
    auto sending{ std::async(std::launch::async, [&] {
        std::ifstream file{ "fixtures/add-execute.itch", std::ios::binary };
        sender.send(file, session, { .drop_packet = 1, .stop_after_session = stop.get_token() });
    }) };
    std::vector<itch::MoldUdp64BookState> statuses;
    std::vector<itch::LiveQuote> quotes;
    auto callback_thread{ std::this_thread::get_id() };
    const auto book{ itch::replay_mold_udp64_live(receiver, std::nullopt, session, {
        .status = [&](const itch::MoldUdp64BookStatus status) { statuses.push_back(status.state); },
        .quote = [&](const itch::LiveQuote& quote) { quotes.push_back(quote); callback_thread = std::this_thread::get_id(); }
    }) };
    stop.request_stop();
    sending.get();
    REQUIRE(statuses.size() == 2);
    CHECK(statuses.front() == itch::MoldUdp64BookState::STALE);
    CHECK(statuses.back() == itch::MoldUdp64BookState::RECOVERED);
    REQUIRE(quotes.size() == 1);
    CHECK(quotes.front().after_recovery);
    CHECK(quotes.front().bid == book.best(itch::Side::BID));
    CHECK(quotes.front().packet_to_quote > std::chrono::nanoseconds{});
    CHECK(callback_thread != std::this_thread::get_id());
    CHECK(receiver.multicast_stats().granted_receive_bytes > 0);
    CHECK(receiver.recovery_socket_stats()->datagrams == 1);
}

TEST_CASE("MoldUDP64 live A/B fills a primary gap and applies duplicate packets once", "[MoldUDP64][live]")
{
    itch::MulticastEndpoint primary{ "239.255.42.99", 0, "127.0.0.1" };
    itch::MulticastEndpoint backup{ "239.255.42.97", 0, "127.0.0.1" };
    itch::MoldUdp64Receiver receiver{ primary, std::chrono::seconds{ 3 } };
    primary.port = receiver.port();
    backup.port = receiver.add_backup_feed(backup);
    const auto session{ itch::make_mold_udp64_session("AB") };
    std::ifstream a{ "fixtures/add-execute.itch", std::ios::binary };
    std::ifstream b{ "fixtures/add-execute.itch", std::ios::binary };
    itch::MoldUdp64Sender{ primary }.send(a, session, { .drop_packet = 1 });
    itch::MoldUdp64Sender{ backup }.send(b, session);

    const auto book{ itch::replay_mold_udp64_live(receiver, std::nullopt, session, {}) };
    REQUIRE(book.best(itch::Side::BID));
    CHECK(book.best(itch::Side::BID)->quantity == 70);
    CHECK(receiver.backup_stats()->datagrams > 0);
    CHECK(book.unknown_order_references() == 0);
}

TEST_CASE("MoldUDP64 sends periodic heartbeats with the next sequence", "[MoldUDP64][live]")
{
    constexpr auto upstream{ "239.255.42.98" };
    itch::MulticastEndpoint sink{ "239.255.42.99", 0, "127.0.0.1" };
    itch::MoldUdp64Receiver receiver{ sink };
    sink.port = receiver.port();
    const itch::test::MulticastRelay relay{ upstream, sink };
    itch::MoldUdp64Sender sender{ { upstream, relay.upstream_port(), "127.0.0.1" } };
    std::ifstream input{ "fixtures/add-execute.itch", std::ios::binary };
    REQUIRE(input.is_open());
    const auto session{ itch::make_mold_udp64_session("HEARTBEAT") };
    sender.send(input, session, { .packet_delay = std::chrono::milliseconds{ 150 },
        .heartbeat_interval = std::chrono::milliseconds{ 20 } });
    bool heartbeat_after_data{};
    std::uint64_t next{ 1 };
    while (true) {
        const auto datagram{ relay.receive() };
        const auto packet{ itch::decode_mold_udp64_packet(datagram) };
        REQUIRE(packet.session == session);
        if (packet.count == itch::mold_udp64_end_of_session) {
            CHECK(packet.sequence == next);
            break;
        }
        if (packet.count == 0) {
            heartbeat_after_data = heartbeat_after_data || (next > 1 && packet.sequence == next);
        } else {
            REQUIRE(packet.sequence == next);
            next += packet.count;
        }
    }
    CHECK(heartbeat_after_data);
}
