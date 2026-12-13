#ifndef ITCH_REPLAY_ORDERBOOK_BINARY_READER_H
#define ITCH_REPLAY_ORDERBOOK_BINARY_READER_H

#include <cstddef>
#include <span>
#include <stdexcept>

using ByteBuffer = std::span<const std::byte>;

inline ByteBuffer read_frame(const ByteBuffer bytes, std::size_t& offset)
{
    constexpr std::size_t length_prefix_size{ 2 };
    constexpr std::size_t high_byte_weight{ 256 };

    if (offset > bytes.size() || bytes.size() - offset < length_prefix_size) {
        throw std::runtime_error{ "Incomplete frame length" };
    }

    const auto length_prefix{ bytes.subspan(offset, length_prefix_size) };
    const auto high_byte{ std::to_integer<std::size_t>(length_prefix.front()) };
    const auto low_byte{ std::to_integer<std::size_t>(length_prefix.back()) };
    const auto payload_length{ high_byte * high_byte_weight + low_byte };
    const auto payload_start{ offset + length_prefix_size };

    if (payload_length > bytes.size() - payload_start) {
        throw std::runtime_error{ "Incomplete frame payload" };
    }

    offset = payload_start + payload_length;

    return bytes.subspan(payload_start, payload_length);
}

#endif // ITCH_REPLAY_ORDERBOOK_BINARY_READER_H
