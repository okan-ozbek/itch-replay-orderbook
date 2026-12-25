#ifndef ITCH_REPLAY_ORDERBOOK_MOLD_UDP64_WIRE_H
#define ITCH_REPLAY_ORDERBOOK_MOLD_UDP64_WIRE_H

#include <itch/feed/mold_udp64.h>

namespace itch::detail {

inline void write_big_endian(std::uint64_t value, const std::span<std::byte> bytes)
{
    for (auto byte{ bytes.rbegin() }; byte != bytes.rend(); ++byte) {
        *byte = static_cast<std::byte>(value & 0xff);
        value >>= 8;
    }
}

void write_mold_udp64_header(
    std::span<std::byte, mold_udp64_header_size> bytes, const MoldUdp64Session& session,
    std::uint64_t sequence, std::uint16_t count
);

} // namespace itch::detail

#endif // ITCH_REPLAY_ORDERBOOK_MOLD_UDP64_WIRE_H
