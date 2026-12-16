#include <itch/replay/inspect.h>

namespace itch {

namespace {

template <typename Input>
MessageCounts count_messages(Input& input)
{
    MessageCounts counts{};
    detail::for_each_frame(input, [&](const ByteBuffer payload) {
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

MessageCounts inspect(std::istream& input, const FrameReader reader)
{
    const detail::StreamFrameInput frames{ input, reader };
    return count_messages(frames);
}

} // namespace itch
