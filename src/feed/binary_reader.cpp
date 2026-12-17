#include <itch/feed/binary_reader.h>

namespace itch {

ByteBuffer read_frame(const ByteBuffer bytes, std::size_t& offset)
{
    constexpr auto length_prefix_size{ detail::length_prefix_size };
    if (offset > bytes.size() || bytes.size() - offset < length_prefix_size) {
        throw std::runtime_error{ "Incomplete frame length" };
    }

    const auto length_prefix{ bytes.subspan(offset, length_prefix_size) };
    const auto payload_length{ detail::decode_payload_length(length_prefix) };
    const auto payload_start{ offset + length_prefix_size };

    if (payload_length > bytes.size() - payload_start) {
        throw std::runtime_error{ "Incomplete frame payload" };
    }

    offset = payload_start + payload_length;

    return bytes.subspan(payload_start, payload_length);
}

namespace detail {

bool read_stream_bytes(std::istream& input, const std::span<std::byte> destination)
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

std::size_t frame_block_storage_size(const std::size_t block_size)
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

FrameBlockRead read_frame_block(std::istream& input, const std::span<std::byte> buffer)
{
    const bool full{ read_stream_bytes(input, buffer) };

    if (!full && (input.bad() || !input.eof())) {
        throw std::runtime_error{ "Could not read frame block" };
    }

    return { static_cast<std::size_t>(input.gcount()), full };
}

void validate_frame_tail(const ByteBuffer remaining)
{
    if (!remaining.empty()) {
        throw std::runtime_error{
            remaining.size() < length_prefix_size ? "Incomplete frame length" : "Incomplete frame payload"
        };
    }
}

ReadAheadBlocks::ReadAheadBlocks(std::istream& input, const std::size_t storage_size)
    : m_input{ input }
    , m_blocks{ Block{ std::vector<std::byte>(storage_size) }, Block{ std::vector<std::byte>(storage_size) } }
    , m_worker{ [this] { fill_blocks(); } }
{
}

ReadAheadBlocks::~ReadAheadBlocks()
{
    {
        const std::lock_guard lock{ m_mutex };
        m_stop = true;
    }
    m_changed.notify_all();
}

ReadAheadBlocks::Block& ReadAheadBlocks::next()
{
    std::unique_lock lock{ m_mutex };

    m_changed.wait(lock, [this] { return m_read != m_written; });

    return m_blocks[m_read % m_blocks.size()];
}

void ReadAheadBlocks::release()
{
    {
        const std::lock_guard lock{ m_mutex };
        ++m_read;
    }

    m_changed.notify_one();
}

void ReadAheadBlocks::fill_blocks()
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

} // namespace detail

} // namespace itch
