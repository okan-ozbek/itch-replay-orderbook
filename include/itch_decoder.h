#ifndef ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H
#define ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H

#include <cstddef>
#include <cstdint>
#include <stdexcept>

#include "byte_buffer.h"

using OrderReference = std::uint64_t;

inline OrderReference decode_add_order_reference(const ByteBuffer payload)
{
    constexpr std::byte add_order_type{ 0x41 };
    constexpr std::size_t add_order_size{ 36 };
    constexpr std::size_t order_reference_offset{ 11 };
    constexpr std::size_t order_reference_size{ 8 };

    if (payload.size() != add_order_size) {
        throw std::runtime_error{ "Invalid ITCH Add Order payload size" };
    }

    if (payload.front() != add_order_type) {
        throw std::runtime_error{ "Expected an ITCH Add Order (A) message" };
    }

    const auto reference_bytes{ payload.subspan(order_reference_offset, order_reference_size) };

    OrderReference order_reference{};

    for (const auto byte : reference_bytes) {
        constexpr std::uint64_t byte_radix{ 256 };

        order_reference = order_reference * byte_radix + std::to_integer<std::uint64_t>(byte);
    }

    return order_reference;
}

#endif // ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H
