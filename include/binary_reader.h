#ifndef ITCH_REPLAY_ORDERBOOK_BINARY_READER_H
#define ITCH_REPLAY_ORDERBOOK_BINARY_READER_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <istream>
#include <limits>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include "byte_buffer.h"

namespace itch {

enum class FrameReader
{
    PER_FRAME,
    BLOCK
};

inline constexpr std::size_t frame_block_size{ 4 * 1024 * 1024 };

} // namespace itch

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

template <typename Visitor>
void for_each_block_frame(std::istream& input, Visitor visit, const std::size_t block_size = frame_block_size)
{
    constexpr std::size_t max_carry{ length_prefix_size + std::numeric_limits<std::uint16_t>::max() - 1 };
    if (block_size == 0 || !std::in_range<std::streamsize>(block_size) ||
        block_size > std::numeric_limits<std::size_t>::max() - max_carry) {
        throw std::invalid_argument{ "Invalid frame block size" };
    }

    std::vector<std::byte> buffer(block_size + max_carry);
    std::size_t carry{};

    while (true) {
        const auto destination{ std::span{ buffer }.subspan(carry, block_size) };
        const bool full_block{ read_stream_bytes(input, destination) };
        if (!full_block && (input.bad() || !input.eof())) {
            throw std::runtime_error{ "Could not read frame block" };
        }

        const auto bytes{ ByteBuffer{ buffer }.first(carry + static_cast<std::size_t>(input.gcount())) };
        std::size_t offset{};

        while (bytes.size() - offset >= length_prefix_size) {
            const auto payload_length{ decode_payload_length(bytes.subspan(offset, length_prefix_size)) };
            if (payload_length == 0) {
                return;
            }

            const auto payload_start{ offset + length_prefix_size };
            if (payload_length > bytes.size() - payload_start) {
                break;
            }

            visit(bytes.subspan(payload_start, payload_length));
            offset = payload_start + payload_length;
        }

        carry = bytes.size() - offset;
        if (!full_block) {
            if (carry == 0) {
                return;
            }
            throw std::runtime_error{ carry < length_prefix_size ? "Incomplete frame length" : "Incomplete frame payload" };
        }

        // Keep only the unfinished frame. Views handed to the visitor are valid during its call.
        if (carry != 0 && offset != 0) {
            std::memmove(buffer.data(), buffer.data() + offset, carry);
        }
    }
}

struct StreamFrameInput
{
    std::istream& stream;
    FrameReader reader;
};

template <typename Visitor>
void for_each_frame(const StreamFrameInput input, Visitor visit)
{
    if (input.reader == FrameReader::BLOCK) {
        for_each_block_frame(input.stream, std::move(visit));
    }
    else {
        for_each_frame(input.stream, std::move(visit));
    }
}

} // namespace itch::detail

#endif // ITCH_REPLAY_ORDERBOOK_BINARY_READER_H
