#ifndef ITCH_REPLAY_ORDERBOOK_VALIDATE_MESSAGE_H
#define ITCH_REPLAY_ORDERBOOK_VALIDATE_MESSAGE_H

#include <cstddef>

#include <itch/feed/byte_buffer.h>

namespace itch::detail {

[[noreturn]]
void throw_invalid_message_size(const char* name);
[[noreturn]]
void throw_unexpected_message_type(std::byte type, const char* name);

inline void validate_message(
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

} // namespace itch::detail

#endif // ITCH_REPLAY_ORDERBOOK_VALIDATE_MESSAGE_H
