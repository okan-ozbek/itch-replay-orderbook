#ifndef ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H
#define ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H

#include <cstddef>
#include <cstdint>
#include <stdexcept>

#include "byte_buffer.h"

using OrderReference = std::uint64_t;
using ShareQuantity = std::uint32_t;

namespace itch::detail {

inline void validate_add_order(const ByteBuffer payload)
{
    constexpr std::byte add_order_type{ 0x41 };
    constexpr std::size_t add_order_size{ 36 };

    if (payload.size() != add_order_size) {
        throw std::runtime_error{ "Invalid ITCH Add Order payload size" };
    }

    if (payload.front() != add_order_type) {
        throw std::runtime_error{ "Expected an ITCH Add Order (A) message" };
    }
}

inline std::uint64_t read_big_endian(const ByteBuffer field)
{
    std::uint64_t value{};

    for (const auto byte : field) {
        constexpr std::uint64_t byte_radix{ 256 };
        
        value = value * byte_radix + std::to_integer<std::uint64_t>(byte);
    }

    return value;
}

} // namespace itch::detail

inline OrderReference decode_add_order_reference(const ByteBuffer payload)
{
    constexpr std::size_t order_reference_offset{ 11 };
    constexpr std::size_t order_reference_size{ 8 };

    itch::detail::validate_add_order(payload);
    const auto reference_bytes{ payload.subspan(order_reference_offset, order_reference_size) };
    return itch::detail::read_big_endian(reference_bytes);
}

inline ShareQuantity decode_add_order_shares(const ByteBuffer payload)
{
    constexpr std::size_t shares_offset{ 20 };
    constexpr std::size_t shares_size{ 4 };

    itch::detail::validate_add_order(payload);
    const auto shares_bytes{ payload.subspan(shares_offset, shares_size) };
    return static_cast<ShareQuantity>(itch::detail::read_big_endian(shares_bytes));
}

#endif // ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H
