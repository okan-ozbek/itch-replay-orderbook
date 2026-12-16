#include "../../include/inspect.h"

namespace {

template <typename Input>
MessageCounts count_messages(Input& input)
{
    MessageCounts counts{};
    itch::detail::for_each_frame(input, [&](const ByteBuffer payload) {
        const auto type{ std::to_integer<std::uint8_t>(payload.front()) };
        ++counts[type];
    });
    return counts;
}

} // namespace

MessageCounts inspect(const ByteBuffer bytes)
{
    return count_messages(bytes);
}

MessageCounts inspect(std::istream& input, const itch::FrameReader reader)
{
    const itch::detail::StreamFrameInput frames{ input, reader };
    return count_messages(frames);
}
