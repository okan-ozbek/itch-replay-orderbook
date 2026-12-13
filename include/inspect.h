#ifndef ITCH_REPLAY_ORDERBOOK_INSPECT_H
#define ITCH_REPLAY_ORDERBOOK_INSPECT_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "binary_reader.h"

using MessageCounts = std::array<std::size_t, std::numeric_limits<std::uint8_t>::max() + 1>;

inline MessageCounts inspect(const ByteBuffer bytes)
{
    MessageCounts counts{};
    itch::detail::for_each_frame(bytes, [&](const ByteBuffer payload) {
        const auto type{ std::to_integer<std::uint8_t>(payload.front()) };
        ++counts[type];
    });
    return counts;
}

#endif // ITCH_REPLAY_ORDERBOOK_INSPECT_H
