#ifndef ITCH_REPLAY_ORDERBOOK_SPSC_QUEUE_H
#define ITCH_REPLAY_ORDERBOOK_SPSC_QUEUE_H

#include <array>
#include <atomic>
#include <cstddef>
#include <optional>
#include <utility>

namespace itch::detail {

// Each end has one owner. Either end can close the queue to wake its peer.
template <typename Item, std::size_t Capacity>
class SpscQueue
{
public:
    static_assert(Capacity > 0);

    bool push(Item&& item)
    {
        const auto write{ m_write.load(std::memory_order_relaxed) };
        for (;;) {
            const auto version{ m_read_event.load(std::memory_order_acquire) };
            if (m_closed.load(std::memory_order_acquire)) {
                return false;
            }
            if (write - m_read.load(std::memory_order_acquire) < Capacity) {
                m_items[write % Capacity] = std::move(item);
                m_write.store(write + 1, std::memory_order_release);
                m_write_event.fetch_add(1, std::memory_order_release);
                m_write_event.notify_one();
                return true;
            }
            m_read_event.wait(version, std::memory_order_relaxed);
        }
    }

    std::optional<Item> pop()
    {
        const auto read{ m_read.load(std::memory_order_relaxed) };
        for (;;) {
            const auto version{ m_write_event.load(std::memory_order_acquire) };
            const bool closed{ m_closed.load(std::memory_order_acquire) };
            if (read != m_write.load(std::memory_order_acquire)) {
                Item item{ std::move(m_items[read % Capacity]) };
                m_read.store(read + 1, std::memory_order_release);
                m_read_event.fetch_add(1, std::memory_order_release);
                m_read_event.notify_one();
                return item;
            }
            if (closed) {
                return std::nullopt;
            }
            m_write_event.wait(version, std::memory_order_relaxed);
        }
    }

    void close()
    {
        m_closed.store(true, std::memory_order_release);
        m_read_event.fetch_add(1, std::memory_order_release);
        m_write_event.fetch_add(1, std::memory_order_release);
        m_read_event.notify_all();
        m_write_event.notify_all();
    }

private:
    alignas(64) std::atomic<std::size_t> m_read{};
    std::atomic<std::size_t> m_read_event{};
    alignas(64) std::atomic<std::size_t> m_write{};
    std::atomic<std::size_t> m_write_event{};
    alignas(64) std::atomic<bool> m_closed{};
    std::array<Item, Capacity> m_items;
};

} // namespace itch::detail

#endif
