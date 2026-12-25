#include <itch/feed/mold_udp64.h>

#include <algorithm>
#include <stdexcept>

#include <itch/feed/binary_reader.h>

#include "mold_udp64_wire.h"

namespace itch {

namespace {

MoldUdp64Request read_header(const ByteBuffer datagram)
{
    MoldUdp64Request header{};
    std::ranges::copy(datagram.first(header.session.size()), header.session.begin());
    for (const auto byte : datagram.subspan(10, 8)) {
        header.sequence = (header.sequence << 8) | std::to_integer<std::uint64_t>(byte);
    }
    header.count = static_cast<std::uint16_t>(detail::decode_payload_length(datagram.subspan(18, 2)));
    return header;
}

} // namespace

void detail::write_mold_udp64_header(
    const std::span<std::byte, mold_udp64_header_size> bytes, const MoldUdp64Session& session,
    const std::uint64_t sequence, const std::uint16_t count
)
{
    std::ranges::copy(session, bytes.begin());
    write_big_endian(sequence, bytes.subspan<10, 8>());
    write_big_endian(count, bytes.subspan<18, 2>());
}

MoldUdp64Session make_mold_udp64_session(const std::string_view name)
{
    MoldUdp64Session session;

    if (name.empty() || name.size() > session.size()) {
        throw std::invalid_argument{ "A MoldUDP64 session name must be 1 to 10 characters" };
    }

    session.fill(std::byte{ ' ' });
    std::ranges::transform(name, session.begin(), [](const char character) {
        if (character < ' ' || character > '~') {
            throw std::invalid_argument{ "A MoldUDP64 session name must use printable ASCII" };
        }
        return static_cast<std::byte>(character);
    });
    return session;
}

MoldUdp64Packet decode_mold_udp64_packet(const ByteBuffer datagram)
{
    if (datagram.size() < mold_udp64_header_size) {
        throw std::runtime_error{ "Incomplete MoldUDP64 packet header" };
    }

    const auto [session, sequence, count]{ read_header(datagram) };
    const MoldUdp64Packet packet{ session, sequence, count, datagram.subspan(mold_udp64_header_size) };

    std::size_t offset{};
    if (packet.count != mold_udp64_end_of_session) {
        for (std::uint16_t index{}; index < packet.count; ++index) {
            read_frame(packet.message_blocks, offset);
        }
    }
    if (offset != packet.message_blocks.size()) {
        throw std::runtime_error{ "Unexpected bytes after MoldUDP64 message blocks" };
    }

    return packet;
}

std::array<std::byte, mold_udp64_header_size> encode_mold_udp64_request(const MoldUdp64Request& request)
{
    if (request.sequence == 0 || request.count == 0) {
        throw std::invalid_argument{ "A MoldUDP64 request needs a nonzero sequence and message count" };
    }
    std::array<std::byte, mold_udp64_header_size> bytes;
    detail::write_mold_udp64_header(bytes, request.session, request.sequence, request.count);
    return bytes;
}

std::optional<MoldUdp64Request> decode_mold_udp64_request(const ByteBuffer datagram)
{
    if (datagram.size() != mold_udp64_header_size) {
        return std::nullopt;
    }
    const auto request{ read_header(datagram) };
    if (request.sequence == 0 || request.count == 0) {
        return std::nullopt;
    }
    return request;
}

} // namespace itch
