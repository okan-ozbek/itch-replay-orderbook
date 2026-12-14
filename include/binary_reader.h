#ifndef ITCH_REPLAY_ORDERBOOK_BINARY_READER_H
#define ITCH_REPLAY_ORDERBOOK_BINARY_READER_H

#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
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

#include "byte_buffer.h"

namespace itch {

enum class FrameReader
{
    PER_FRAME,
    BLOCK,
    READ_AHEAD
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
void for_each_frame(const ByteBuffer bytes, Visitor visit)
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
void for_each_frame(std::istream& input, Visitor visit)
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

inline constexpr std::size_t frame_block_carry{ length_prefix_size + std::numeric_limits<std::uint16_t>::max() - 1 };

inline std::size_t frame_block_storage_size(const std::size_t block_size)
{
    if (
        block_size == 0 ||
        !std::in_range<std::streamsize>(block_size) ||
        block_size > std::numeric_limits<std::size_t>::max() - frame_block_carry
    ) {
        throw std::invalid_argument{ "Invalid frame block size" };
    }

    return block_size + frame_block_carry;
}

struct FrameBlockRead
{
    std::size_t size;
    bool full;
};

inline FrameBlockRead read_frame_block(std::istream& input, const std::span<std::byte> buffer)
{
    const bool full{ read_stream_bytes(input, buffer) };

    if (!full && (input.bad() || !input.eof())) {
        throw std::runtime_error{ "Could not read frame block" };
    }

    return { static_cast<std::size_t>(input.gcount()), full };
}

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

inline void validate_frame_tail(const ByteBuffer remaining)
{
    if (!remaining.empty()) {
        throw std::runtime_error{
            remaining.size() < length_prefix_size ? "Incomplete frame length" : "Incomplete frame payload"
        };
    }
}

template <typename Visitor>
void for_each_block_frame(std::istream& input, Visitor visit, const std::size_t block_size = frame_block_size)
{
    std::vector<std::byte> buffer(frame_block_storage_size(block_size));
    std::size_t carry{};

    while (true) {
        const auto destination{ std::span{ buffer }.subspan(carry, block_size) };
        const auto [size, full]{ read_frame_block(input, destination) };
        const auto bytes{ ByteBuffer{ buffer }.first(carry + size) };
        const auto remaining{ visit_complete_frames(bytes, visit) };

        if (!remaining) {
            return;
        }

        if (!full) {
            validate_frame_tail(*remaining);
            return;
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
        std::exception_ptr error;
    };

    ReadAheadBlocks(std::istream& input, const std::size_t storage_size)
        : m_input{ input }
        , m_blocks{ Block{ std::vector<std::byte>(storage_size) }, Block{ std::vector<std::byte>(storage_size) } }
        , m_worker{ [this] { fill_blocks(); } }
    {
    }

    ~ReadAheadBlocks()
    {
        {
            const std::lock_guard lock{ m_mutex };
            m_stop = true;
        }
        m_changed.notify_all();
    }

    Block& next()
    {
        std::unique_lock lock{ m_mutex };

        m_changed.wait(lock, [this] { return m_read != m_written; });

        return m_blocks[m_read % m_blocks.size()];
    }

    void release()
    {
        {
            const std::lock_guard lock{ m_mutex };
            ++m_read;
        }

        m_changed.notify_one();
    }

private:
    void fill_blocks()
    {
        while (true) {
            Block* block{};
            {
                std::unique_lock lock{ m_mutex };

                m_changed.wait(lock, [this] { return m_stop || m_written - m_read < m_blocks.size(); });

                if (m_stop) {
                    return;
                }

                block = &m_blocks[m_written % m_blocks.size()];
            }

            try {
                block->read = read_frame_block(m_input, std::span{ block->bytes }.subspan(frame_block_carry));
            }
            catch (...) {
                block->error = std::current_exception();
            }

            const bool last{ block->error || !block->read.full };
            {
                const std::lock_guard lock{ m_mutex };
                ++m_written;
            }

            m_changed.notify_one();

            if (last) {
                return;
            }
        }
    }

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
void for_each_read_ahead_frame(std::istream& input, Visitor visit, const std::size_t block_size = frame_block_size)
{
    ReadAheadBlocks blocks{ input, frame_block_storage_size(block_size) };
    std::vector<std::byte> remainder(frame_block_carry);
    std::size_t carry{};

    while (true) {
        auto& block{ blocks.next() };

        if (block.error) {
            std::rethrow_exception(block.error);
        }

        const auto offset{ frame_block_carry - carry };

        std::memcpy(block.bytes.data() + offset, remainder.data(), carry);

        const auto bytes{ ByteBuffer{ block.bytes }.subspan(offset, carry + block.read.size) };
        const auto remaining{ visit_complete_frames(bytes, visit) };

        if (!remaining) {
            return;
        }

        if (!block.read.full) {
            validate_frame_tail(*remaining);
            return;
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
void for_each_frame(const StreamFrameInput input, Visitor visit)
{
    if (input.reader == FrameReader::BLOCK) {
        for_each_block_frame(input.stream, std::move(visit));
    }
    else if (input.reader == FrameReader::READ_AHEAD) {
        for_each_read_ahead_frame(input.stream, std::move(visit));
    }
    else {
        for_each_frame(input.stream, std::move(visit));
    }
}

} // namespace itch::detail

#endif // ITCH_REPLAY_ORDERBOOK_BINARY_READER_H
