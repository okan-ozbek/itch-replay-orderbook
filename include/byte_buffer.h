#ifndef ITCH_REPLAY_ORDERBOOK_BYTE_BUFFER_H
#define ITCH_REPLAY_ORDERBOOK_BYTE_BUFFER_H

#include <cstddef>
#include <span>

// A read-only view into bytes owned by the caller.
using ByteBuffer = std::span<const std::byte>;

#endif // ITCH_REPLAY_ORDERBOOK_BYTE_BUFFER_H
