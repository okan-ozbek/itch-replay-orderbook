#ifndef ITCH_REPLAY_ORDERBOOK_TYPES_H
#define ITCH_REPLAY_ORDERBOOK_TYPES_H

#include <compare>
#include <cstdint>

namespace itch {

using OrderReference = std::uint64_t;
using LevelQuantity = std::uint64_t;

struct Price
{
    std::uint32_t units{};

    constexpr Price() noexcept = default;

    explicit constexpr Price(const std::uint32_t value) noexcept
        : units{ value }
    {
    }

    constexpr auto operator<=>(const Price&) const = default;
};

struct Quantity
{
    std::uint32_t shares{};

    constexpr Quantity() noexcept = default;

    explicit constexpr Quantity(const std::uint32_t value) noexcept
        : shares{ value }
    {
    }

    constexpr auto operator<=>(const Quantity&) const = default;
};

enum class Side : std::uint8_t
{
    BID,
    ASK,
};

} // namespace itch

#endif // ITCH_REPLAY_ORDERBOOK_TYPES_H
