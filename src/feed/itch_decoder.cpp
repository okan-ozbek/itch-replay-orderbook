#include "../../include/itch_decoder.h"

#include "../../include/order_event.h"

#include <stdexcept>
#include <string>

namespace {

constexpr std::size_t order_reference_offset{ 11 };

[[noreturn]] void throw_invalid_message_size(const char* name)
{
    throw std::runtime_error{ std::string{ "Invalid ITCH " } + name + " payload size" };
}

[[noreturn]] void throw_unexpected_message_type(const std::byte type, const char* name)
{
    throw std::runtime_error{
        std::string{ "Expected an ITCH " } + name + " (" + std::to_integer<char>(type) + ") message"
    };
}

void validate_message(
    const ByteBuffer payload,
    const std::byte type,
    const std::size_t size,
    const char* name
)
{
    if (payload.size() != size) [[unlikely]] {
        throw_invalid_message_size(name);
    }

    if (payload.front() != type) [[unlikely]] {
        throw_unexpected_message_type(type, name);
    }
}

Side decode_side(const std::byte indicator)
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

OrderQuantityChange decode_quantity_change(const ByteBuffer payload)
{
    constexpr std::size_t shares_offset{ 19 };

    return {
        .reference = itch::detail::read_big_endian<OrderReference>(payload, order_reference_offset),
        .shares = itch::detail::read_big_endian<ShareQuantity>(payload, shares_offset),
    };
}

} // namespace

AddOrder decode_add_order(const ByteBuffer payload)
{
    constexpr std::size_t add_order_size{ 36 };
    constexpr std::size_t attributed_add_order_size{ 40 };
    constexpr std::size_t side_offset{ 19 };
    constexpr std::size_t shares_offset{ 20 };
    constexpr std::size_t price_offset{ 32 };

    if (!payload.empty() && payload.front() == itch::attributed_add_order_type) {
        validate_message(
            payload, itch::attributed_add_order_type, attributed_add_order_size, "Attributed Add Order"
        );
    } else {
        validate_message(payload, itch::add_order_type, add_order_size, "Add Order");
    }

    return {
        .reference = itch::detail::read_big_endian<OrderReference>(payload, order_reference_offset),
        .shares = itch::detail::read_big_endian<ShareQuantity>(payload, shares_offset),
        .price = itch::detail::read_big_endian<Price>(payload, price_offset),
        .side = decode_side(payload[side_offset]),
    };
}

OrderQuantityChange decode_execute_order(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 31 };

    validate_message(payload, itch::execute_order_type, message_size, "Execute Order");

    return decode_quantity_change(payload);
}

PricedExecution decode_execute_order_with_price(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 36 };
    constexpr std::size_t price_offset{ 32 };

    validate_message(
        payload, itch::execute_order_with_price_type, message_size, "Order Executed With Price"
    );

    const auto [reference, shares]{ decode_quantity_change(payload) };

    return {
        .reference = reference,
        .shares = shares,
        .execution_price = itch::detail::read_big_endian<Price>(payload, price_offset),
    };
}

OrderQuantityChange decode_cancel_order(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 23 };

    validate_message(payload, itch::cancel_order_type, message_size, "Cancel Order");

    return decode_quantity_change(payload);
}

OrderReference decode_delete_order_reference(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 19 };

    validate_message(payload, itch::delete_order_type, message_size, "Delete Order");

    return itch::detail::read_big_endian<OrderReference>(payload, order_reference_offset);
}

OrderReplacement decode_replace_order(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 35 };
    constexpr std::size_t new_reference_offset{ 19 };
    constexpr std::size_t shares_offset{ 27 };
    constexpr std::size_t price_offset{ 31 };

    validate_message(payload, itch::replace_order_type, message_size, "Order Replace");

    return {
        .old_reference = itch::detail::read_big_endian<OrderReference>(payload, order_reference_offset),
        .new_reference = itch::detail::read_big_endian<OrderReference>(payload, new_reference_offset),
        .shares = itch::detail::read_big_endian<ShareQuantity>(payload, shares_offset),
        .price = itch::detail::read_big_endian<Price>(payload, price_offset),
    };
}

StockDirectoryEntry decode_stock_directory(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 39 };
    constexpr std::size_t stock_offset{ 11 };
    constexpr std::size_t stock_size{ 8 };

    validate_message(payload, itch::stock_directory_type, message_size, "Stock Directory");

    const auto stock{ payload.subspan(stock_offset, stock_size) };
    const std::string_view symbol{ reinterpret_cast<const char*>(stock.data()), stock.size() };
    const auto last_character{ symbol.find_last_not_of(' ') };

    if (last_character == std::string_view::npos) {
        throw std::runtime_error{ "Empty ITCH Stock Directory symbol" };
    }

    return { .locate = decode_stock_locate(payload), .symbol = symbol.substr(0, last_character + 1) };
}

void validate_system_event(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 12 };
    validate_message(payload, itch::system_event_type, message_size, "System Event");
}

namespace itch {

OrderEvent decode_order_event(const ByteBuffer payload)
{
    if (payload.empty()) {
        throw std::runtime_error{ "Empty ITCH order message" };
    }

    // Group wire variants for the same operation to keep the remaining switch small.
    const auto type{ payload.front() };
    if (type == add_order_type || type == attributed_add_order_type) {
        const auto [reference, shares, price, side]{ decode_add_order(payload) };

        return Order{
            .id = reference,
            .quantity = shares,
            .price = price,
            .side = side
        };
    }
    if (type == execute_order_type || type == execute_order_with_price_type) {
        if (type == execute_order_type) {
            return OrderExecuted{ decode_execute_order(payload) };
        }

        const auto execution{ decode_execute_order_with_price(payload) };

        return OrderExecuted{ { execution.reference, execution.shares } };
    }

    switch (type) {
    case cancel_order_type:
        return OrderCanceled{ decode_cancel_order(payload) };
    case delete_order_type:
        return OrderDeleted{ decode_delete_order_reference(payload) };
    case replace_order_type:
        return decode_replace_order(payload);
    default:
        throw std::runtime_error{ "Unsupported ITCH message type in replay" };
    }
}

} // namespace itch
