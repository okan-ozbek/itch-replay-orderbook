#ifndef ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H
#define ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H

#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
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

template <typename UInt, std::size_t Width = sizeof(UInt)>
inline UInt read_big_endian(const ByteBuffer payload, const std::size_t offset)
{
    const auto bytes{ payload.subspan(offset, Width) };
    constexpr auto native_order{ std::endian::native };

    if constexpr (Width == sizeof(UInt) && (native_order == std::endian::little || native_order == std::endian::big)) {
        UInt value{};
        std::memcpy(&value, bytes.data(), sizeof(value));
        if constexpr (native_order == std::endian::little) {
            value = std::byteswap(value);
        }
        return value;
    }
    else {
        constexpr unsigned int byte_radix{ 256 };
        UInt value{};

        for (const auto byte : bytes) {
            value = static_cast<UInt>(value * byte_radix + std::to_integer<UInt>(byte));
        }

        return value;
    }
}

} // namespace itch::detail

// Symbol replay reads these fields while scanning the feed, before decoding matching orders.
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

inline StockLocate decode_stock_locate(const ByteBuffer payload)
{
    constexpr std::size_t locate_offset{ 1 };
    if (payload.size() < locate_offset + sizeof(StockLocate)) {
        throw std::runtime_error{ "Incomplete ITCH stock locate" };
    }

    return itch::detail::read_big_endian<StockLocate>(payload, locate_offset);
}

AddOrder decode_add_order(const ByteBuffer payload);

OrderQuantityChange decode_execute_order(const ByteBuffer payload);

PricedExecution decode_execute_order_with_price(const ByteBuffer payload);

OrderQuantityChange decode_cancel_order(const ByteBuffer payload);

OrderReference decode_delete_order_reference(const ByteBuffer payload);

OrderReplacement decode_replace_order(const ByteBuffer payload);

StockDirectoryEntry decode_stock_directory(const ByteBuffer payload);

void validate_system_event(const ByteBuffer payload);

#endif // ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H
