#ifndef ITCH_REPLAY_ORDERBOOK_INDEXED_ORDERBOOK_H
#define ITCH_REPLAY_ORDERBOOK_INDEXED_ORDERBOOK_H

#include <concepts>
#include <memory>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

#include <itch/orderbook/detail/dense_order_index.h>
#include <itch/orderbook/detail/flat_order_index.h>
#include <itch/orderbook/orderbook.h>
#include <itch/orderbook/detail/price_ladder_levels.h>

namespace itch {

namespace detail {

template <
    template <typename> typename Allocator = std::allocator,
    typename Index = FlatOrderIndex<Allocator>
>
class IndexedLadderBook
{
    struct Level
    {
        LevelQuantity quantity{};
        OrderSlot first{ no_order_slot };
        OrderSlot last{ no_order_slot };
    };

    using Levels = PriceLadderLevels<Level, Allocator>;

    struct BookLevels;
    using LevelsAllocator = Allocator<BookLevels>;
    using LevelsTraits = std::allocator_traits<LevelsAllocator>;

    struct BookLevels
    {
        // Retain the allocator that owns this allocation for the deleter.
        [[no_unique_address]] LevelsAllocator allocator;
        Levels bids;
        Levels asks;

        BookLevels(const LevelsAllocator& owner, const LadderWindow window)
            : allocator{ owner }
            , bids{ window }
            , asks{ window }
        {
        }

        BookLevels(const LevelsAllocator& owner, const BookLevels& other)
            : allocator{ owner }
            , bids{ other.bids }
            , asks{ other.asks }
        {
        }
    };

    struct BookLevelsDeleter
    {
        using pointer = typename LevelsTraits::pointer;

        void operator()(const pointer allocation) const noexcept
        {
            auto* levels{ std::to_address(allocation) };
            auto allocator{ levels->allocator };
            LevelsTraits::destroy(allocator, levels);
            LevelsTraits::deallocate(allocator, allocation, 1);
        }
    };

    using BookLevelsOwner = std::unique_ptr<BookLevels, BookLevelsDeleter>;

    struct RestingOrder
    {
        OrderReference id{};
        Levels::ValueType* price_level{};
        Quantity quantity{};
        Side side{};
        OrderSlot previous{ no_order_slot };
        OrderSlot next{ no_order_slot };
    };

public:
    IndexedLadderBook() = default;

    explicit IndexedLadderBook(const LadderWindow window)
        : m_window{ window }
    {
    }

    explicit IndexedLadderBook(const std::size_t reference_count, const LadderWindow window = {})
        requires std::constructible_from<Index, std::size_t>
        : m_window{ window }
        , m_index{ reference_count }
    {
    }

    IndexedLadderBook(const IndexedLadderBook& other)
        : m_window{ other.m_window }
        , m_levels{ other.m_levels ? allocate_book_levels(*other.m_levels) : nullptr }
        , m_index{ other.m_index }
        , m_orders{ other.m_orders }
        , m_free{ other.m_free }
        , m_unknown_order_references{ other.m_unknown_order_references }
    {
        for (auto& order : m_orders) {
            if (order.price_level) {
                order.price_level = levels_for(order.side)->find(order.price_level->first).level;
            }
        }
    }

    IndexedLadderBook(IndexedLadderBook&&) = default;

    IndexedLadderBook& operator=(IndexedLadderBook&& other) noexcept(
        std::is_nothrow_move_assignable_v<Index> && std::is_nothrow_move_assignable_v<decltype(m_orders)>
    )
    {
        if (this != &other) {
            m_window = other.m_window;
            m_levels = std::move(other.m_levels);
            m_index = std::move(other.m_index);
            m_orders = std::move(other.m_orders);
            m_free = other.m_free;
            m_unknown_order_references = other.m_unknown_order_references;
        }

        return *this;
    }


    IndexedLadderBook& operator=(const IndexedLadderBook& other)
    {
        if (this != &other) {
            *this = IndexedLadderBook{ other };
        }

        return *this;
    }

    void add(const Order& order)
    {
        insert_order(order, "Order reference already exists");
    }

    void execute(const OrderReference reference, const Quantity quantity)
    {
        reduce(reference, quantity);
    }

    void cancel(const OrderReference reference, const Quantity quantity)
    {
        reduce(reference, quantity);
    }

    void remove(const OrderReference reference)
    {
        reduce(reference, std::nullopt);
    }

    void replace(
        const OrderReference old_reference,
        const OrderReference new_reference,
        const Quantity quantity,
        const Price price
    )
    {
        const auto position{ m_index.find(old_reference) };

        if (position.slot == no_order_slot) {
            ++m_unknown_order_references;
            return;
        }

        const auto side{ m_orders[position.slot].side };
        insert_order({ new_reference, quantity, price, side }, "Replacement order reference already exists");

        try {
            remove(old_reference);
        }
        catch (...) {
            remove(new_reference);
            throw;
        }
    }

    [[nodiscard]] std::size_t unknown_order_references() const noexcept
    {
        return m_unknown_order_references;
    }

    [[nodiscard]]
    BestQuote best(const Side side) const
    {
        if (!m_levels) {
            return std::nullopt;
        }

        if (const auto* levels{ levels_for(side) }) {
            if (const auto* level{ levels->best_level(side) }) {
                return Quote{ level->first, level->second.quantity };
            }
        }

        return std::nullopt;
    }

    [[nodiscard]]
    BookOrders<Allocator> find(const Price price)
    {
        if (!m_levels) {
            return {};
        }

        if (const auto bid{ m_levels->bids.find(price) }; bid != m_levels->bids.end()) {
            return orders_at(bid->second);
        }

        if (const auto ask{ m_levels->asks.find(price) }; ask != m_levels->asks.end()) {
            return orders_at(ask->second);
        }

        return {};
    }

private:
    LadderWindow m_window{};
    // Keep the storage at the same address when the book moves.
    BookLevelsOwner m_levels{ allocate_book_levels(m_window) };
    Index m_index;
    std::vector<RestingOrder, Allocator<RestingOrder>> m_orders;
    OrderSlot m_free{ no_order_slot };
    std::size_t m_unknown_order_references{};

    template <typename... Args>
    static BookLevelsOwner allocate_book_levels(Args&&... args)
    {
        LevelsAllocator allocator{};
        const auto allocation{ LevelsTraits::allocate(allocator, 1) };
        try {
            LevelsTraits::construct(allocator, std::to_address(allocation), allocator, std::forward<Args>(args)...);
        } catch (...) {
            LevelsTraits::deallocate(allocator, allocation, 1);
            throw;
        }

        return BookLevelsOwner{ allocation };
    }

    [[nodiscard]]
    Levels* levels_for(const Side side) noexcept
    {
        return const_cast<Levels*>(std::as_const(*this).levels_for(side));
    }

    [[nodiscard]]
    const Levels* levels_for(const Side side) const noexcept
    {
        switch (side) {
        case Side::BID:
            return &m_levels->bids;
        case Side::ASK:
            return &m_levels->asks;
        }

        return nullptr;
    }

    void insert_order(const Order& order, const char* duplicate_error)
    {
        if (order.side != Side::BID && order.side != Side::ASK) {
            return;
        }

        const auto position{ m_index.prepare_insert(order.id) };

        if (position.slot != no_order_slot) {
            throw std::runtime_error{ duplicate_error };
        }

        if (!m_levels) [[unlikely]] {
            // A moved-from book can allocate fresh levels on its first valid add.
            m_levels = allocate_book_levels(m_window);
            m_free = no_order_slot;
        }

        auto& levels{ order.side == Side::BID ? m_levels->bids : m_levels->asks };
        const auto slot{ claim_slot(order) };

        try {
            const auto price_level{ levels.try_emplace(order.price).first.level };
            auto& level{ price_level->second };
            m_orders[slot].price_level = price_level;
            m_orders[slot].previous = level.last;

            if (level.last == no_order_slot) {
                level.first = slot;
            }
            else {
                m_orders[level.last].next = slot;
            }

            level.last = slot;
            level.quantity += order.quantity.shares;
        }
        catch (...) {
            release_slot(slot);
            throw;
        }

        m_index.insert(position.bucket, order.id, slot);
    }

    [[nodiscard]]
    OrderSlot claim_slot(const Order& order)
    {
        if (m_free != no_order_slot) {
            const auto slot{ m_free };

            m_free = m_orders[slot].next;
            m_orders[slot] = { order.id, nullptr, order.quantity, order.side };

            return slot;
        }

        if (m_orders.size() >= no_order_slot) {
            throw std::length_error{ "Order storage is full" };
        }

        const auto slot{ static_cast<OrderSlot>(m_orders.size()) };

        m_orders.push_back({ order.id, nullptr, order.quantity, order.side });

        return slot;
    }

    void release_slot(const OrderSlot slot) noexcept
    {
        m_orders[slot].price_level = nullptr;
        m_orders[slot].next = m_free;
        m_free = slot;
    }

    void reduce(const OrderReference reference, const std::optional<Quantity> requested)
    {
        const auto position{ m_index.find(reference) };

        if (position.slot == no_order_slot) {
            ++m_unknown_order_references;
            return;
        }

        auto& resting{ m_orders[position.slot] };
        auto& level{ resting.price_level->second };
        const auto quantity{ requested.value_or(resting.quantity) };

        if (quantity > resting.quantity) {
            throw std::runtime_error{ "Fill quantity exceeds order quantity" };
        }

        resting.quantity.shares -= quantity.shares;
        level.quantity -= quantity.shares;

        if (resting.quantity == Quantity{}) {
            unlink(level, resting);

            if (level.first == no_order_slot) {
                auto& levels{ *levels_for(resting.side) };
                levels.erase(levels.find(resting.price_level->first));
            }

            m_index.erase(position.bucket);
            release_slot(position.slot);
        }
    }

    void unlink(Level& level, const RestingOrder& resting) noexcept
    {
        if (resting.previous == no_order_slot) {
            level.first = resting.next;
        }
        else {
            m_orders[resting.previous].next = resting.next;
        }

        if (resting.next == no_order_slot) {
            level.last = resting.previous;
        }
        else {
            m_orders[resting.next].previous = resting.previous;
        }
    }

    [[nodiscard]]
    BookOrders<Allocator> orders_at(const Level& level) const
    {
        BookOrders<Allocator> orders;

        for (auto slot{ level.first }; slot != no_order_slot; slot = m_orders[slot].next) {
            const auto& order{ m_orders[slot] };
            orders.push_back({ order.id, order.quantity, order.price_level->first, order.side });
        }

        return orders;
    }
};

} // namespace detail

using IndexedLadderOrderbook = detail::IndexedLadderBook<>;
using DenseIndexedLadderOrderbook = detail::IndexedLadderBook<
    std::allocator, detail::DenseOrderIndex<std::allocator>
>;

} // namespace itch

#endif // ITCH_REPLAY_ORDERBOOK_INDEXED_ORDERBOOK_H
