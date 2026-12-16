#ifndef ITCH_REPLAY_ORDERBOOK_TYPES_H
#define ITCH_REPLAY_ORDERBOOK_TYPES_H

#include <cstdint>

using OrderReference = std::uint64_t;
using Price = std::uint32_t;
using Quantity = std::uint32_t;

enum class Side : std::uint8_t
{
    BID,
    ASK,
};

#endif // ITCH_REPLAY_ORDERBOOK_TYPES_H
