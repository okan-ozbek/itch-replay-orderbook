//
// Created by Okan Özbek on 11/12/2026.
//

#ifndef ITCH_REPLAY_ORDERBOOK_ORDERBOOK_H
#define ITCH_REPLAY_ORDERBOOK_ORDERBOOK_H

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

#include <itch/orderbook/detail/price_ladder_levels.h>
#include <itch/orderbook/detail/sorted_vector_levels.h>
#include <itch/orderbook/order.h>

namespace itch {

struct Quote
{
    Price price;
    LevelQuantity quantity{};

    constexpr auto operator<=>(const Quote&) const = default;
};

using BestQuote = std::optional<Quote>;

using Orders = std::vector<Order>;

namespace detail {

[[noreturn]]
inline void throw_missing_orderbook_state(const char* message)
{
    throw std::logic_error{ message };
}

template <template <typename> typename Allocator>
using BookOrders = std::vector<Order, Allocator<Order>>;

template <typename Levels>
auto best_price_level(const Levels& levels, const Side side)
{
    return levels.empty() ? nullptr : (side == Side::BID ? &*levels.rbegin() : &*levels.begin());
}

template <typename LevelOrders, template <typename> typename Allocator>
const auto* best_price_level(const PriceLadderLevels<LevelOrders, Allocator>& levels, const Side side)
{
    return levels.best_level(side);
}

template <typename PriceLevels, template <typename> typename Allocator = std::allocator>
class BasicOrderbook
{
public:
    BasicOrderbook()
    {
        // Use more buckets to reduce collisions on the order-reference lookup path.
        m_table.max_load_factor(0.8f);
    }

    explicit BasicOrderbook(const LadderWindow window)
        requires std::constructible_from<PriceLevels, LadderWindow>
        : m_bids{ window }
        , m_asks{ window }
    {
        m_table.max_load_factor(0.8f);
    }

    BasicOrderbook(const BasicOrderbook&) = default;
    BasicOrderbook(BasicOrderbook&&) = default;
    BasicOrderbook& operator=(BasicOrderbook&&) = default;

    BasicOrderbook& operator=(const BasicOrderbook& other)
    {
        if (this != &other) {
            *this = BasicOrderbook{ other };
        }

        return *this;
    }

    void add(const Order& order)
    {
        insert_order(order, "Order reference already exists");
    }

    void execute(const OrderReference id, const Quantity quantity)
    {
        reduce_quantity(id, quantity);
    }

    void cancel(const OrderReference id, const Quantity quantity)
    {
        reduce_quantity(id, quantity);
    }

    void remove(const OrderReference id)
    {
        reduce_quantity(id, std::nullopt);
    }

    void replace(
        const OrderReference old_id,
        const OrderReference new_id,
        const Quantity quantity,
        const Price price
    )
    {
        const auto old_order{ m_table.find(old_id) };
        if (old_order == m_table.end()) {
            ++m_unknown_order_references;
            return;
        }

        const auto side{ old_order->second.side };
        insert_order({ new_id, quantity, price, side }, "Replacement order reference already exists");

        try {
            remove(old_id);
        } catch (...) {
            remove(new_id);
            throw;
        }
    }

    [[nodiscard]] std::size_t unknown_order_references() const noexcept
    {
        return m_unknown_order_references;
    }

    [[nodiscard]] BestQuote best(const Side side) const
    {
        if (side == Side::BID) {
            return best_at(m_bids, side);
        }

        if (side == Side::ASK) {
            return best_at(m_asks, side);
        }

        return std::nullopt;
    }

    [[nodiscard]]
    BookOrders<Allocator> find(const Price price)
    {
        if (const auto bid{ m_bids.find(price) }; bid != m_bids.end()) {
            return bid->second;
        }

        if (const auto ask{ m_asks.find(price) }; ask != m_asks.end()) {
            return ask->second;
        }

        return {};
    }

private:
    using OrderIndex = std::unordered_map<
        OrderReference,
        Order,
        std::hash<OrderReference>,
        std::equal_to<OrderReference>,
        Allocator<std::pair<const OrderReference, Order>>
    >;

    PriceLevels m_bids{};
    PriceLevels m_asks{};
    OrderIndex m_table{};
    std::size_t m_unknown_order_references{};

    PriceLevels* levels_for(const Side side)
    {
        switch (side) {
        case Side::BID:
            return &m_bids;
        case Side::ASK:
            return &m_asks;
        }

        return nullptr;
    }

    static BestQuote best_at(const PriceLevels& levels, const Side side)
    {
        const auto* level{ best_price_level(levels, side) };
        if (!level) {
            return std::nullopt;
        }

        const auto& [price, orders]{ *level };
        LevelQuantity total{};
        for (const auto& order : orders) {
            total += order.quantity.shares;
        }
        return Quote{ price, total };
    }

    void insert_order(const Order& order, const char* duplicate_error)
    {
        auto* levels{ levels_for(order.side) };
        if (!levels) {
            return;
        }

        const auto [indexed, inserted]{ m_table.try_emplace(order.id, order) };
        if (!inserted) [[unlikely]] {
            throw std::runtime_error{ duplicate_error };
        }

        try {
            levels->try_emplace(order.price).first->second.push_back(order);
        } catch (...) {
            m_table.erase(indexed);

            const auto level{ levels->find(order.price) };

            if (level != levels->end() && level->second.empty()) {
                levels->erase(level);
            }
            throw;
        }
    }

    void reduce_quantity(const OrderReference id, const std::optional<Quantity> requested_quantity)
    {
        const auto indexed_order{ m_table.find(id) };
        if (indexed_order == m_table.end()) {
            ++m_unknown_order_references;
            return;
        }

        const auto& order{ indexed_order->second };
        if (auto* levels{ levels_for(order.side) }) {
            reduce_at_level(*levels, indexed_order, requested_quantity.value_or(order.quantity));
        }
    }

    void reduce_at_level(PriceLevels& levels, const OrderIndex::iterator indexed_order, const Quantity quantity)
    {
        auto& order{ indexed_order->second };
        const auto level{ levels.find(order.price) };
        if (level == levels.end()) [[unlikely]] {
            throw_missing_orderbook_state("Indexed order has no price level");
        }

        auto& orders{ level->second };
        if (orders.empty()) [[unlikely]] {
            throw_missing_orderbook_state("Price level is empty");
        }

        const auto resting_order = std::find_if(
            orders.begin(),
            orders.end(),
            [id = indexed_order->first](const Order& candidate) { return candidate.id == id; }
        );
        if (resting_order == orders.end()) [[unlikely]] {
            throw_missing_orderbook_state("Indexed order is missing from its price level");
        }

        order.fill(quantity);
        resting_order->quantity = order.quantity;

        if (order.is_filled()) {
            orders.erase(resting_order);
            if (orders.empty()) {
                levels.erase(level);
            }
            m_table.erase(indexed_order);
        }
    }
};

template <template <typename> typename Allocator>
using MapBook = BasicOrderbook<MapLevels<BookOrders<Allocator>, Allocator>, Allocator>;

template <template <typename> typename Allocator>
using SortedVectorBook = BasicOrderbook<SortedVectorLevels<BookOrders<Allocator>, Allocator>, Allocator>;

template <template <typename> typename Allocator>
using PriceLadderBook = BasicOrderbook<PriceLadderLevels<BookOrders<Allocator>, Allocator>, Allocator>;

} // namespace detail

using Orderbook = detail::MapBook<std::allocator>;
using SortedVectorOrderbook = detail::SortedVectorBook<std::allocator>;
using PriceLadderOrderbook = detail::PriceLadderBook<std::allocator>;

} // namespace itch

#endif //ITCH_REPLAY_ORDERBOOK_ORDERBOOK_H
