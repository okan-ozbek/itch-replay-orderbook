#ifndef ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H
#define ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

#include "byte_buffer.h"
#include "order_types.h"

using ShareQuantity = std::uint32_t;

struct AddOrder
{
    OrderReference reference;
    ShareQuantity shares;
    Price price;
    Side side;
};

struct OrderQuantityChange
{
    OrderReference reference;
    ShareQuantity shares;
};

struct OrderReplacement
{
    OrderReference old_reference;
    OrderReference new_reference;
    ShareQuantity shares;
    Price price;
};

namespace itch {

inline constexpr std::byte add_order_type{ 0x41 };
inline constexpr std::byte delete_order_type{ 0x44 };
inline constexpr std::byte execute_order_type{ 0x45 };
inline constexpr std::byte replace_order_type{ 0x55 };
inline constexpr std::byte cancel_order_type{ 0x58 };

} // namespace itch

namespace itch::detail {

inline constexpr std::size_t order_reference_offset{ 11 };

inline void validate_message(
    const ByteBuffer payload,
    const std::byte type,
    const std::size_t size,
    const char* name
)
{
    if (payload.size() != size) {
        throw std::runtime_error{ std::string{ "Invalid ITCH " } + name + " payload size" };
    }

    if (payload.front() != type) {
        throw std::runtime_error{
            std::string{ "Expected an ITCH " } + name + " (" + std::to_integer<char>(type) + ") message"
        };
    }
}

template <typename UInt>
inline UInt read_big_endian(const ByteBuffer payload, const std::size_t offset)
{
    constexpr unsigned int byte_radix{ 256 };
    UInt value{};

    for (const auto byte : payload.subspan(offset, sizeof(UInt))) {
        value = value * byte_radix + std::to_integer<UInt>(byte);
    }

    return value;
}

inline Side decode_side(const std::byte indicator)
{
    constexpr std::byte buy_indicator{ 0x42 };  // ASCII 'B'
    constexpr std::byte sell_indicator{ 0x53 }; // ASCII 'S'

    switch (indicator) {
    case buy_indicator:
        return Side::BID;
    case sell_indicator:
        return Side::ASK;
    default:
        throw std::runtime_error{ "Invalid ITCH Add Order side" };
    }
}

inline OrderQuantityChange decode_quantity_change(const ByteBuffer payload)
{
    constexpr std::size_t shares_offset{ 19 };
    return {
        .reference = read_big_endian<OrderReference>(payload, order_reference_offset),
        .shares = read_big_endian<ShareQuantity>(payload, shares_offset),
    };
}

} // namespace itch::detail

inline AddOrder decode_add_order(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 36 };
    constexpr std::size_t side_offset{ 19 };
    constexpr std::size_t shares_offset{ 20 };
    constexpr std::size_t price_offset{ 32 };

    itch::detail::validate_message(payload, itch::add_order_type, message_size, "Add Order");

    return {
        .reference = itch::detail::read_big_endian<OrderReference>(payload, itch::detail::order_reference_offset),
        .shares = itch::detail::read_big_endian<ShareQuantity>(payload, shares_offset),
        .price = itch::detail::read_big_endian<Price>(payload, price_offset),
        .side = itch::detail::decode_side(payload[side_offset]),
    };
}

inline OrderQuantityChange decode_execute_order(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 31 };
    itch::detail::validate_message(payload, itch::execute_order_type, message_size, "Execute Order");
    return itch::detail::decode_quantity_change(payload);
}

inline OrderQuantityChange decode_cancel_order(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 23 };
    itch::detail::validate_message(payload, itch::cancel_order_type, message_size, "Cancel Order");
    return itch::detail::decode_quantity_change(payload);
}

inline OrderReference decode_delete_order_reference(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 19 };
    itch::detail::validate_message(payload, itch::delete_order_type, message_size, "Delete Order");
    return itch::detail::read_big_endian<OrderReference>(payload, itch::detail::order_reference_offset);
}

inline OrderReplacement decode_replace_order(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 35 };
    constexpr std::size_t new_reference_offset{ 19 };
    constexpr std::size_t shares_offset{ 27 };
    constexpr std::size_t price_offset{ 31 };

    itch::detail::validate_message(payload, itch::replace_order_type, message_size, "Order Replace");

    return {
        .old_reference = itch::detail::read_big_endian<OrderReference>(payload, itch::detail::order_reference_offset),
        .new_reference = itch::detail::read_big_endian<OrderReference>(payload, new_reference_offset),
        .shares = itch::detail::read_big_endian<ShareQuantity>(payload, shares_offset),
        .price = itch::detail::read_big_endian<Price>(payload, price_offset),
    };
}

#endif // ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H
