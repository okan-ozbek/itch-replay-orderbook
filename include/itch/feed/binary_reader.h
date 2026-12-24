#ifndef ITCH_REPLAY_ORDERBOOK_BINARY_READER_H
#define ITCH_REPLAY_ORDERBOOK_BINARY_READER_H

#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <exception>
#include <istream>
#include <limits>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

#include <itch/feed/byte_buffer.h>

namespace itch {

enum class FrameReader
{
    PER_FRAME,
    BLOCK,
    READ_AHEAD
};

inline constexpr std::size_t frame_block_size{ 4 * 1024 * 1024 };

ByteBuffer read_frame(ByteBuffer bytes, std::size_t& offset);

namespace detail {

inline constexpr std::size_t length_prefix_size{ 2 };

enum class FrameTermination
{
    END_OF_INPUT,
    SESSION_END_MARKER
};

inline std::size_t decode_payload_length(const ByteBuffer length_prefix)
{
    constexpr std::size_t high_byte_weight{ 256 };
    const auto high_byte{ std::to_integer<std::size_t>(length_prefix.front()) };
    const auto low_byte{ std::to_integer<std::size_t>(length_prefix.back()) };
    return high_byte * high_byte_weight + low_byte;
}

template <typename Visitor>
FrameTermination for_each_frame(const ByteBuffer bytes, Visitor visit)
{
    std::size_t offset{};
    while (offset < bytes.size()) {
        const auto payload{ read_frame(bytes, offset) };
        if (payload.empty()) {
            return FrameTermination::SESSION_END_MARKER;
        }

        visit(payload);
    }

    return FrameTermination::END_OF_INPUT;
}

bool read_stream_bytes(std::istream& input, std::span<std::byte> destination);

template <typename Visitor>
FrameTermination for_each_frame(std::istream& input, Visitor visit)
{
    std::array<std::byte, length_prefix_size> length_prefix{};
    std::vector<std::byte> buffer;

    while (true) {
        if (!read_stream_bytes(input, length_prefix)) {
            if (input.bad() || !input.eof()) {
                throw std::runtime_error{ "Could not read frame length" };
            }

            if (input.gcount() == 0) {
                return FrameTermination::END_OF_INPUT;
            }

            throw std::runtime_error{ "Incomplete frame length" };
        }

        const auto payload_length{ decode_payload_length(length_prefix) };

        if (payload_length == 0) {
            return FrameTermination::SESSION_END_MARKER;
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

inline constexpr std::size_t frame_block_carry{ length_prefix_size + std::numeric_limits<std::uint16_t>::max() - 1 };

std::size_t frame_block_storage_size(std::size_t block_size);

struct FrameBlockRead
{
    std::size_t size;
    bool full;
};

FrameBlockRead read_frame_block(std::istream& input, std::span<std::byte> buffer);

template <typename Visitor>
std::optional<ByteBuffer> visit_complete_frames(const ByteBuffer bytes, Visitor& visit)
{
    std::size_t offset{};

    while (bytes.size() - offset >= length_prefix_size) {
        const auto payload_length{ decode_payload_length(bytes.subspan(offset, length_prefix_size)) };

        if (payload_length == 0) {
            return std::nullopt;
        }

        const auto payload_start{ offset + length_prefix_size };

        if (payload_length > bytes.size() - payload_start) {
            break;
        }

        visit(bytes.subspan(payload_start, payload_length));
        offset = payload_start + payload_length;
    }

    return bytes.subspan(offset);
}

void validate_frame_tail(ByteBuffer remaining);

template <typename Visitor>
FrameTermination for_each_block_frame(std::istream& input, Visitor visit, const std::size_t block_size = frame_block_size)
{
    std::vector<std::byte> buffer(frame_block_storage_size(block_size));
    std::size_t carry{};

    while (true) {
        const auto destination{ std::span{ buffer }.subspan(carry, block_size) };
        const auto [size, full]{ read_frame_block(input, destination) };
        const auto bytes{ ByteBuffer{ buffer }.first(carry + size) };
        const auto remaining{ visit_complete_frames(bytes, visit) };

        if (!remaining) {
            return FrameTermination::SESSION_END_MARKER;
        }

        if (!full) {
            validate_frame_tail(*remaining);
            return FrameTermination::END_OF_INPUT;
        }

        // Keep only the unfinished frame. Views handed to the visitor are valid during its call.
        carry = remaining->size();

        if (carry != 0 && remaining->data() != buffer.data()) {
            std::memmove(buffer.data(), remaining->data(), carry);
        }
    }
}

class ReadAheadBlocks
{
public:
    struct Block
    {
        std::vector<std::byte> bytes;
        FrameBlockRead read{};
        std::exception_ptr error{};
    };

    ReadAheadBlocks(std::istream& input, std::size_t storage_size);

    ~ReadAheadBlocks();

    Block& next();

    void release();

private:
    void fill_blocks();

    std::istream& m_input;
    std::array<Block, 2> m_blocks;
    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::size_t m_read{};
    std::size_t m_written{};
    bool m_stop{};
    // Destroy the worker before the slots and synchronization state.
    std::jthread m_worker;
};

template <typename Visitor>
FrameTermination for_each_read_ahead_frame(std::istream& input, Visitor visit, const std::size_t block_size = frame_block_size)
{
    ReadAheadBlocks blocks{ input, frame_block_storage_size(block_size) };
    std::vector<std::byte> remainder(frame_block_carry);
    std::size_t carry{};

    while (true) {
        auto&[bytes, read, error]{ blocks.next() };

        if (error) {
            std::rethrow_exception(error);
        }

        const auto offset{ frame_block_carry - carry };

        std::memcpy(bytes.data() + offset, remainder.data(), carry);

        const auto byte_span{ ByteBuffer{ bytes }.subspan(offset, carry + read.size) };
        const auto remaining{ visit_complete_frames(byte_span, visit) };

        if (!remaining) {
            return FrameTermination::SESSION_END_MARKER;
        }

        if (!read.full) {
            validate_frame_tail(*remaining);
            return FrameTermination::END_OF_INPUT;
        }

        carry = remaining->size();
        std::memcpy(remainder.data(), remaining->data(), carry);
        blocks.release();
    }
}

struct StreamFrameInput
{
    std::istream& stream;
    FrameReader reader;
};

template <typename Visitor>
FrameTermination for_each_frame(const StreamFrameInput input, Visitor visit)
{
    if (input.reader == FrameReader::BLOCK) {
        return for_each_block_frame(input.stream, std::move(visit));
    }
    if (input.reader == FrameReader::READ_AHEAD) {
        return for_each_read_ahead_frame(input.stream, std::move(visit));
    }
    return for_each_frame(input.stream, std::move(visit));
}

} // namespace detail

} // namespace itch

#endif // ITCH_REPLAY_ORDERBOOK_BINARY_READER_H
