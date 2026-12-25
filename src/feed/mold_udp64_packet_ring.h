#ifndef ITCH_REPLAY_ORDERBOOK_MOLD_UDP64_PACKET_RING_H
#define ITCH_REPLAY_ORDERBOOK_MOLD_UDP64_PACKET_RING_H

#include <algorithm>
#include <array>
#include <limits>
#include <memory>

#include <itch/feed/mold_udp64.h>

namespace itch::detail {

inline constexpr std::size_t packet_blocks_capacity{ MoldUdp64Sender::packet_size_limit - mold_udp64_header_size };

class PacketRing
{
public:
    static constexpr auto no_slot{ std::numeric_limits<std::size_t>::max() };

    explicit PacketRing(const std::size_t byte_capacity)
        : m_capacity{ byte_capacity / packet_blocks_capacity }
        , m_slots{ m_capacity ? std::make_unique_for_overwrite<Slot[]>(m_capacity) : nullptr }
        , m_released{ m_capacity ? std::make_unique_for_overwrite<std::size_t[]>(m_capacity) : nullptr }
    {}

    std::size_t acquire(const std::size_t bytes)
    {
        if (bytes > packet_blocks_capacity) {
            return no_slot;
        }
        if (m_unused < m_capacity) {
            return m_unused++;
        }
        if (m_available == 0) {
            return no_slot;
        }
        const auto slot{ m_released[m_head] };
        m_head = (m_head + 1) % m_capacity;
        --m_available;
        return slot;
    }

    void release(const std::size_t slot)
    {
        if (slot != no_slot) {
            m_released[m_tail] = slot;
            m_tail = (m_tail + 1) % m_capacity;
            ++m_available;
        }
    }

    ByteBuffer store(const std::size_t slot, const ByteBuffer blocks)
    {
        auto& destination{ m_slots[slot] };
        std::ranges::copy(blocks, destination.begin());
        return ByteBuffer{ destination }.first(blocks.size());
    }

private:
    using Slot = std::array<std::byte, packet_blocks_capacity>;
    std::size_t m_capacity;
    std::unique_ptr<Slot[]> m_slots;
    std::unique_ptr<std::size_t[]> m_released;
    std::size_t m_unused{};
    std::size_t m_head{};
    std::size_t m_tail{};
    std::size_t m_available{};
};

} // namespace itch::detail

#endif // ITCH_REPLAY_ORDERBOOK_MOLD_UDP64_PACKET_RING_H
