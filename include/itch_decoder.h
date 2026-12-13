#ifndef ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H
#define ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H

#include <cstddef>
#include <cstdint>
#include <stdexcept>

#include "byte_buffer.h"
#include "order_types.h"

using ShareQuantity = std::uint32_t;

namespace itch {

inline constexpr std::byte add_order_type{ 0x41 };
inline constexpr std::byte delete_order_type{ 0x44 };
inline constexpr std::byte execute_order_type{ 0x45 };
inline constexpr std::byte replace_order_type{ 0x55 };
inline constexpr std::byte cancel_order_type{ 0x58 };

} // namespace itch

namespace itch::detail {

inline void validate_add_order(const ByteBuffer payload)
{
    if (constexpr std::size_t add_order_size{ 36 }; payload.size() != add_order_size) {
        throw std::runtime_error{ "Invalid ITCH Add Order payload size" };
    }

    if (payload.front() != add_order_type) {
        throw std::runtime_error{ "Expected an ITCH Add Order (A) message" };
    }
}

inline void validate_delete_order(const ByteBuffer payload)
{
    if (constexpr std::size_t delete_order_size{ 19 }; payload.size() != delete_order_size) {
        throw std::runtime_error{ "Invalid ITCH Delete Order payload size" };
    }

    if (payload.front() != delete_order_type) {
        throw std::runtime_error{ "Expected an ITCH Delete Order (D) message" };
    }
}

inline void validate_execute_order(const ByteBuffer payload)
{
    if (constexpr std::size_t execute_order_size{ 31 }; payload.size() != execute_order_size) {
        throw std::runtime_error{ "Invalid ITCH Execute Order payload size" };
    }

    if (payload.front() != execute_order_type) {
        throw std::runtime_error{ "Expected an ITCH Execute Order (E) message" };
    }
}

inline void validate_cancel_order(const ByteBuffer payload)
{
    if (constexpr std::size_t cancel_order_size{ 23 }; payload.size() != cancel_order_size) {
        throw std::runtime_error{ "Invalid ITCH Cancel Order payload size" };
    }

    if (payload.front() != cancel_order_type) {
        throw std::runtime_error{ "Expected an ITCH Cancel Order (F) message" };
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

inline Side decode_add_order_side(const ByteBuffer payload)
{
    constexpr std::byte buy_indicator{ 0x42 };  // ASCII 'B'
    constexpr std::byte sell_indicator{ 0x53 }; // ASCII 'S'

    itch::detail::validate_add_order(payload);

    switch (constexpr std::size_t side_offset{ 19 }; payload[side_offset]) {
    case buy_indicator:
        return Side::BID;
    case sell_indicator:
        return Side::ASK;
    default:
        throw std::runtime_error{ "Invalid ITCH Add Order side" };
    }
}

inline Price decode_add_order_price(const ByteBuffer payload)
{
    constexpr std::size_t price_offset{ 32 };
    constexpr std::size_t price_size{ 4 };

    itch::detail::validate_add_order(payload);

    const auto price_bytes{ payload.subspan(price_offset, price_size) };
    return static_cast<Price>(itch::detail::read_big_endian(price_bytes));
}

inline OrderReference decode_execute_order_reference(const ByteBuffer payload)
{
    constexpr std::size_t order_reference_offset{ 11 };
    constexpr std::size_t order_reference_size{ 8 };

    itch::detail::validate_execute_order(payload);

    const auto reference_bytes{ payload.subspan(order_reference_offset, order_reference_size) };

    return itch::detail::read_big_endian(reference_bytes);
}

inline ShareQuantity decode_execute_order_shares(const ByteBuffer payload)
{
    constexpr std::size_t shares_offset{ 19 };
    constexpr std::size_t shares_size{ 4 };

    itch::detail::validate_execute_order(payload);

    const auto shares_bytes{ payload.subspan(shares_offset, shares_size) };

    return static_cast<ShareQuantity>(itch::detail::read_big_endian(shares_bytes));
}

inline OrderReference decode_cancel_order_reference(const ByteBuffer payload)
{
    constexpr std::size_t order_reference_offset{ 11 };
    constexpr std::size_t order_reference_size{ 8 };

    itch::detail::validate_cancel_order(payload);

    const auto reference_bytes{ payload.subspan(order_reference_offset, order_reference_size) };

    return itch::detail::read_big_endian(reference_bytes);
}

inline ShareQuantity decode_cancel_order_shares(const ByteBuffer payload)
{
    constexpr std::size_t shares_offset{ 19 };
    constexpr std::size_t shares_size{ 4 };

    itch::detail::validate_cancel_order(payload);

    const auto shares_bytes{ payload.subspan(shares_offset, shares_size) };

    return static_cast<ShareQuantity>(itch::detail::read_big_endian(shares_bytes));
}

inline OrderReference decode_delete_order_reference(const ByteBuffer payload)
{
    constexpr std::size_t order_reference_offset{ 11 };
    constexpr std::size_t order_reference_size{ 8 };

    itch::detail::validate_delete_order(payload);

    const auto reference_bytes{ payload.subspan(order_reference_offset, order_reference_size) };

    return itch::detail::read_big_endian(reference_bytes);
}

struct OrderReplacement
{
    OrderReference old_reference;
    OrderReference new_reference;
    ShareQuantity shares;
    Price price;
};

inline OrderReplacement decode_replace_order(const ByteBuffer payload)
{
    if (constexpr std::size_t replace_order_size{ 35 }; payload.size() != replace_order_size) {
        throw std::runtime_error{ "Invalid ITCH Order Replace payload size" };
    }

    if (payload.front() != itch::replace_order_type) {
        throw std::runtime_error{ "Expected an ITCH Order Replace (U) message" };
    }

    constexpr std::size_t old_reference_offset{ 11 };
    constexpr std::size_t new_reference_offset{ 19 };
    constexpr std::size_t reference_size{ 8 };
    constexpr std::size_t shares_offset{ 27 };
    constexpr std::size_t shares_size{ 4 };
    constexpr std::size_t price_offset{ 31 };
    constexpr std::size_t price_size{ 4 };

    const auto old_reference_bytes{ payload.subspan(old_reference_offset, reference_size) };
    const auto new_reference_bytes{ payload.subspan(new_reference_offset, reference_size) };
    const auto shares_bytes{ payload.subspan(shares_offset, shares_size) };
    const auto price_bytes{ payload.subspan(price_offset, price_size) };

    return {
        .old_reference = itch::detail::read_big_endian(old_reference_bytes),
        .new_reference = itch::detail::read_big_endian(new_reference_bytes),
        .shares = static_cast<ShareQuantity>(itch::detail::read_big_endian(shares_bytes)),
        .price = static_cast<Price>(itch::detail::read_big_endian(price_bytes)),
    };
}

#endif // ITCH_REPLAY_ORDERBOOK_ITCH_DECODER_H
