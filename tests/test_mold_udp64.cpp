#include <array>
#include <chrono>
#include <fstream>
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
