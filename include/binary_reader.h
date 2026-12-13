#ifndef ITCH_REPLAY_ORDERBOOK_BINARY_READER_H
#define ITCH_REPLAY_ORDERBOOK_BINARY_READER_H

#include <array>
#include <cstddef>
#include <istream>
#include <span>
#include <stdexcept>
#include <vector>

#include "byte_buffer.h"

namespace itch::detail {

inline constexpr std::size_t length_prefix_size{ 2 };

inline std::size_t decode_payload_length(const ByteBuffer length_prefix)
{
    constexpr std::size_t high_byte_weight{ 256 };
    const auto high_byte{ std::to_integer<std::size_t>(length_prefix.front()) };
    const auto low_byte{ std::to_integer<std::size_t>(length_prefix.back()) };
    return high_byte * high_byte_weight + low_byte;
}

} // namespace itch::detail

inline ByteBuffer read_frame(const ByteBuffer bytes, std::size_t& offset)
{
    constexpr auto length_prefix_size{ itch::detail::length_prefix_size };
    if (offset > bytes.size() || bytes.size() - offset < length_prefix_size) {
        throw std::runtime_error{ "Incomplete frame length" };
    }

    const auto length_prefix{ bytes.subspan(offset, length_prefix_size) };
    const auto payload_length{ itch::detail::decode_payload_length(length_prefix) };
    const auto payload_start{ offset + length_prefix_size };

    if (payload_length > bytes.size() - payload_start) {
        throw std::runtime_error{ "Incomplete frame payload" };
    }

    offset = payload_start + payload_length;

    return bytes.subspan(payload_start, payload_length);
}

namespace itch::detail {

template <typename Visitor>
inline void for_each_frame(const ByteBuffer bytes, Visitor visit)
{
    std::size_t offset{};
    while (offset < bytes.size()) {
        const auto payload{ read_frame(bytes, offset) };
        if (payload.empty()) {
            return;
        }

        visit(payload);
    }
}

inline bool read_stream_bytes(std::istream& input, const std::span<std::byte> destination)
{
    try {
        return static_cast<bool>(input.read(
            reinterpret_cast<char*>(destination.data()),
            static_cast<std::streamsize>(destination.size())
        ));
    } catch (const std::ios_base::failure&) {
        if (input.eof() && !input.bad()) {
            return false;
        }
        throw;
    }
}

template <typename Visitor>
inline void for_each_frame(std::istream& input, Visitor visit)
{
    std::array<std::byte, length_prefix_size> length_prefix{};
    std::vector<std::byte> buffer;

    while (true) {
        if (!read_stream_bytes(input, length_prefix)) {
            if (input.bad() || !input.eof()) {
                throw std::runtime_error{ "Could not read frame length" };
            }
            if (input.gcount() == 0) {
                return;
            }
            throw std::runtime_error{ "Incomplete frame length" };
        }

        const auto payload_length{ decode_payload_length(length_prefix) };
        if (payload_length == 0) {
            return;
        }

        if (buffer.size() < payload_length) {
            buffer.resize(payload_length);
        }
        const auto payload{ std::span{ buffer }.first(payload_length) };
        if (!read_stream_bytes(input, payload)) {
            throw std::runtime_error{
                input.eof() && !input.bad() ? "Incomplete frame payload" : "Could not read frame payload"
            };
        }

        visit(ByteBuffer{ payload });
    }
}

} // namespace itch::detail

#endif // ITCH_REPLAY_ORDERBOOK_BINARY_READER_H
