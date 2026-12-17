#ifndef ITCH_REPLAY_ORDERBOOK_BYTE_BUFFER_H
#define ITCH_REPLAY_ORDERBOOK_BYTE_BUFFER_H

#include <cstddef>
#include <span>

namespace itch {

using ByteBuffer = std::span<const std::byte>;

} // namespace itch

#endif // ITCH_REPLAY_ORDERBOOK_BYTE_BUFFER_H
