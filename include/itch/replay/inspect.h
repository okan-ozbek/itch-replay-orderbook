#ifndef ITCH_REPLAY_ORDERBOOK_INSPECT_H
#define ITCH_REPLAY_ORDERBOOK_INSPECT_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

#include <itch/feed/binary_reader.h>

namespace itch {

using MessageCounts = std::array<std::size_t, std::numeric_limits<std::uint8_t>::max() + 1>;

MessageCounts inspect(const ByteBuffer bytes);

MessageCounts inspect(std::istream& input, const FrameReader reader = FrameReader::PER_FRAME);

} // namespace itch

#endif // ITCH_REPLAY_ORDERBOOK_INSPECT_H
