#ifndef ITCH_REPLAY_ORDERBOOK_INSPECT_H
#define ITCH_REPLAY_ORDERBOOK_INSPECT_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <limits>

#include "binary_reader.h"

using MessageCounts = std::array<std::size_t, std::numeric_limits<std::uint8_t>::max() + 1>;

namespace itch::detail {

template <typename Input>
inline MessageCounts count_messages(Input& input)
{
    MessageCounts counts{};
    for_each_frame(input, [&](const ByteBuffer payload) {
        const auto type{ std::to_integer<std::uint8_t>(payload.front()) };
        ++counts[type];
    });
    return counts;
}

} // namespace itch::detail

inline MessageCounts inspect(const ByteBuffer bytes)
{
    return itch::detail::count_messages(bytes);
}

inline MessageCounts inspect(std::istream& input, const itch::FrameReader reader = itch::FrameReader::PER_FRAME)
{
    const itch::detail::StreamFrameInput frames{ input, reader };
    return itch::detail::count_messages(frames);
}

#endif // ITCH_REPLAY_ORDERBOOK_INSPECT_H
