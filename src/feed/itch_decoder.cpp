#include <itch/feed/itch_decoder.h>

#include <stdexcept>
#include <string>

#include "validate_message.h"

namespace itch {

namespace detail {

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

} // namespace detail

StockDirectoryEntry decode_stock_directory(const ByteBuffer payload)
{
    constexpr std::size_t message_size{ 39 };
    constexpr std::size_t stock_offset{ 11 };
    constexpr std::size_t stock_size{ 8 };

    detail::validate_message(payload, stock_directory_type, message_size, "Stock Directory");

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
    detail::validate_message(payload, system_event_type, message_size, "System Event");
}

} // namespace itch
