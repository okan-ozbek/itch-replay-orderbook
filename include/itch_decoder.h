#ifndef ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H
#define ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

#include "byte_buffer.h"
#include "order_types.h"

using ShareQuantity = std::uint32_t;
using StockLocate = std::uint16_t;
using ItchTimestamp = std::chrono::nanoseconds;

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

struct PricedExecution
{
    OrderReference reference;
    ShareQuantity shares;
    Price execution_price;
};

struct StockDirectoryEntry
{
    StockLocate locate;
    std::string_view symbol;
};

struct OrderReplacement
{
    OrderReference old_reference;
    OrderReference new_reference;
    ShareQuantity shares;
    Price price;
};

namespace itch {

inline constexpr std::byte add_order_type{ 'A' };
inline constexpr std::byte execute_order_with_price_type{ 'C' };
inline constexpr std::byte delete_order_type{ 'D' };
inline constexpr std::byte execute_order_type{ 'E' };
inline constexpr std::byte attributed_add_order_type{ 'F' };
inline constexpr std::byte stock_directory_type{ 'R' };
inline constexpr std::byte system_event_type{ 'S' };
inline constexpr std::byte replace_order_type{ 'U' };
inline constexpr std::byte cancel_order_type{ 'X' };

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

template <typename UInt, std::size_t Width = sizeof(UInt)>
inline UInt read_big_endian(const ByteBuffer payload, const std::size_t offset)
{
    constexpr unsigned int byte_radix{ 256 };
    UInt value{};

    for (const auto byte : payload.subspan(offset, Width)) {
        value = static_cast<UInt>(value * byte_radix + std::to_integer<UInt>(byte));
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

inline ItchTimestamp decode_timestamp(const ByteBuffer payload)
{
    constexpr std::size_t timestamp_offset{ 5 };
    constexpr std::size_t timestamp_size{ 6 };

    if (payload.size() < timestamp_offset + timestamp_size) {
        throw std::runtime_error{ "Incomplete ITCH timestamp" };
    }

    const auto nanoseconds{ itch::detail::read_big_endian<std::uint64_t, timestamp_size>(payload, timestamp_offset) };

    return ItchTimestamp{ static_cast<ItchTimestamp::rep>(nanoseconds) };
}

inline AddOrder decode_add_order(const ByteBuffer payload)
{
    constexpr std::size_t add_order_size{ 36 };
    constexpr std::size_t attributed_add_order_size{ 40 };
    constexpr std::size_t side_offset{ 19 };
    constexpr std::size_t shares_offset{ 20 };
    constexpr std::size_t price_offset{ 32 };

    if (!payload.empty() && payload.front() == itch::attributed_add_order_type) {
        itch::detail::validate_message(
            payload, itch::attributed_add_order_type, attributed_add_order_size, "Attributed Add Order"
        );
    } else {
        itch::detail::validate_message(payload, itch::add_order_type, add_order_size, "Add Order");
    }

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

inline PricedExecution decode_execute_order_with_price(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 36 };
    constexpr std::size_t price_offset{ 32 };

    itch::detail::validate_message(
        payload, itch::execute_order_with_price_type, message_size, "Order Executed With Price"
    );

    const auto [reference, shares]{ itch::detail::decode_quantity_change(payload) };

    return {
        .reference = reference,
        .shares = shares,
        .execution_price = itch::detail::read_big_endian<Price>(payload, price_offset),
    };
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

inline StockLocate decode_stock_locate(const ByteBuffer payload)
{
    constexpr std::size_t locate_offset{ 1 };
    if (payload.size() < locate_offset + sizeof(StockLocate)) {
        throw std::runtime_error{ "Incomplete ITCH stock locate" };
    }

    return itch::detail::read_big_endian<StockLocate>(payload, locate_offset);
}

inline StockDirectoryEntry decode_stock_directory(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 39 };
    constexpr std::size_t stock_offset{ 11 };
    constexpr std::size_t stock_size{ 8 };

    itch::detail::validate_message(payload, itch::stock_directory_type, message_size, "Stock Directory");

    const auto stock{ payload.subspan(stock_offset, stock_size) };
    const std::string_view symbol{ reinterpret_cast<const char*>(stock.data()), stock.size() };
    const auto last_character{ symbol.find_last_not_of(' ') };

    if (last_character == std::string_view::npos) {
        throw std::runtime_error{ "Empty ITCH Stock Directory symbol" };
    }

    return { .locate = decode_stock_locate(payload), .symbol = symbol.substr(0, last_character + 1) };
}

inline void validate_system_event(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 12 };
    itch::detail::validate_message(payload, itch::system_event_type, message_size, "System Event");
}

#endif // ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H
