//
// Created by Okan Özbek on 11/12/2026.
//

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <random>
#include <span>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include <itch/orderbook/apply_order_event.h>
#include <itch/orderbook/indexed_orderbook.h>
#include <itch/orderbook/order_event.h>
#include <itch/orderbook/orderbook.h>

namespace {

template <typename Book>
concept AcceptsSwappedReplaceArguments = requires (Book& book, itch::Price price, itch::Quantity quantity) {
    book.replace(1, 2, price, quantity);
};

static_assert(!AcceptsSwappedReplaceArguments<itch::Orderbook>);
static_assert(!AcceptsSwappedReplaceArguments<itch::IndexedLadderOrderbook>);

template <typename T>
struct FailOrderAllocation
{
    using value_type = T;

    FailOrderAllocation() = default;
    template <typename U>
    FailOrderAllocation(const FailOrderAllocation<U>&) noexcept {}

    T* allocate(const std::size_t count)
    {
        if constexpr (std::same_as<T, itch::Order>) {
            throw std::bad_alloc{};
        }
        else {
            return std::allocator<T>{}.allocate(count);
        }
    }

    void deallocate(T* allocation, const std::size_t count) noexcept
    {
        std::allocator<T>{}.deallocate(allocation, count);
    }

    template <typename U>
    bool operator==(const FailOrderAllocation<U>&) const noexcept { return true; }
};

using MapBookWithFailingAllocations = itch::detail::MapBook<FailOrderAllocation>;
using SortedVectorBookWithFailingAllocations = itch::detail::SortedVectorBook<FailOrderAllocation>;
using PriceLadderBookWithFailingAllocations = itch::detail::PriceLadderBook<FailOrderAllocation>;

template <typename Book>
Book make_test_book()
{
    if constexpr (std::same_as<Book, itch::DenseIndexedLadderOrderbook>) {
        return Book{ 16 };
    } else {
        return Book{};
    }
}

} // namespace

TEMPLATE_TEST_CASE(
    "A failed order allocation leaves no quote or order reference",
    "[Orderbook]",
    MapBookWithFailingAllocations,
    SortedVectorBookWithFailingAllocations,
    PriceLadderBookWithFailingAllocations
)
{
    TestType book;
    const itch::Order order{ 1, itch::Quantity{ 10 }, itch::Price{ 999900 }, itch::Side::BID };

    CHECK_THROWS_AS(book.add(order), std::bad_alloc);
    CHECK_FALSE(book.best(itch::Side::BID).has_value());
    CHECK_THROWS_AS(book.add(order), std::bad_alloc);
    CHECK_FALSE(book.best(itch::Side::BID).has_value());
}

TEST_CASE("Orderbook::add() should add the right amount to the given side", "[Orderbook]")
{
    itch::Orderbook  book{};

    SECTION("Add BID")
    {
        book.add({ 100, itch::Quantity{ 100 }, itch::Price{ 999900 }, itch::Side::BID });
        book.add({ 101, itch::Quantity{ 200 }, itch::Price{ 999800 }, itch::Side::BID });
        book.add({ 102, itch::Quantity{ 25 }, itch::Price{ 999900 }, itch::Side::BID });

        const auto value{ book.best(itch::Side::BID) };

        REQUIRE(value->price == itch::Price{ 999900 });
        REQUIRE(value->quantity == 125);
    }

    SECTION("Add ASK")
    {
        book.add({ 103, itch::Quantity{ 80 }, itch::Price{ 1000200 }, itch::Side::ASK });
        book.add({ 104, itch::Quantity{ 40 }, itch::Price{ 1000100 }, itch::Side::ASK });

        const auto value{ book.best(itch::Side::ASK) };

        REQUIRE(value->price == itch::Price{ 1000100 });
        REQUIRE(value->quantity == 40);
    }
}

TEST_CASE("Orderbook::best() should return the best price and quantity for the given side", "[Orderbook]")
{
    itch::Orderbook book{};

    SECTION("Empty best")
    {
        const auto best_bid{ book.best(itch::Side::BID) };
        const auto best_ask{ book.best(itch::Side::ASK) };

        REQUIRE(!best_bid.has_value());
        REQUIRE(!best_ask.has_value());
    }

    SECTION("Best BID")
    {
        book.add({ 100, itch::Quantity{ 100 }, itch::Price{ 999900 }, itch::Side::BID });
        book.add({ 101, itch::Quantity{ 200 }, itch::Price{ 999800 }, itch::Side::BID });
        book.add({ 102, itch::Quantity{ 25 }, itch::Price{ 999900 }, itch::Side::BID });

        const auto value{ book.best(itch::Side::BID) };

        REQUIRE(value->price == itch::Price{ 999900 });
        REQUIRE(value->quantity == 125);
    }

    SECTION("Best ASK")
    {
        book.add({ 103, itch::Quantity{ 80 }, itch::Price{ 1000200 }, itch::Side::ASK });
        book.add({ 104, itch::Quantity{ 40 }, itch::Price{ 1000100 }, itch::Side::ASK });

        const auto value{ book.best(itch::Side::ASK) };

        REQUIRE(value->price == itch::Price{ 1000100 });
        REQUIRE(value->quantity == 40);
    }

    SECTION("Empty best BID after full execution")
    {
        book.add({ 100, itch::Quantity{ 125 }, itch::Price{ 999900 }, itch::Side::BID });

        book.execute(100, itch::Quantity{ 70 });

        const auto value{ book.best(itch::Side::BID) };

        REQUIRE(value.has_value());
        REQUIRE(value->price == itch::Price{ 999900 });
        REQUIRE(value->quantity == 55);

        book.execute(100, itch::Quantity{ 55 });

        REQUIRE_FALSE(book.best(itch::Side::BID).has_value());
    }
}

TEST_CASE("Orderbook::execute() should remove orders when filled", "[Orderbook]")
{
    SECTION("Execute BID")
    {
        itch::Orderbook book{};

        book.add({ 100, itch::Quantity{ 100 }, itch::Price{ 999900 }, itch::Side::BID });
        book.add({ 101, itch::Quantity{ 200 }, itch::Price{ 999800 }, itch::Side::BID });
        book.add({ 102, itch::Quantity{ 25 }, itch::Price{ 999900 }, itch::Side::BID });

        book.execute(100, itch::Quantity{ 100 });

        const auto value{ book.best(itch::Side::BID) };

        REQUIRE(value->price == itch::Price{ 999900 });
        REQUIRE(value->quantity == 25);
    }

    SECTION("Partial execute should lower quantity")
    {
        itch::Orderbook  book{};

        book.add({ 100, itch::Quantity{ 100 }, itch::Price{ 999900 }, itch::Side::BID });
        book.add({ 101, itch::Quantity{ 200 }, itch::Price{ 999800 }, itch::Side::BID });
        book.add({ 102, itch::Quantity{ 25 }, itch::Price{ 999900 }, itch::Side::BID });

        book.execute(100, itch::Quantity{ 50 });

        const auto value{ book.best(itch::Side::BID) };

        REQUIRE(value->price == itch::Price{ 999900 });
        REQUIRE(value->quantity == 75);
    }
}

TEST_CASE("Orderbook::cancel() reduces resting quantity and removes empty price levels", "[Orderbook]")
{
    itch::Orderbook book{};
    book.add({ 100, itch::Quantity{ 100 }, itch::Price{ 999900 }, itch::Side::BID });
    book.add({ 101, itch::Quantity{ 40 }, itch::Price{ 999800 }, itch::Side::BID });

    book.execute(100, itch::Quantity{ 30 });
    book.cancel(100, itch::Quantity{ 20 });

    const auto partial_bid{ book.best(itch::Side::BID) };
    REQUIRE(partial_bid.has_value());
    CHECK(partial_bid->price == itch::Price{ 999900 });
    CHECK(partial_bid->quantity == 50);

    REQUIRE_THROWS_AS(book.cancel(100, itch::Quantity{ 51 }), std::runtime_error);
    book.cancel(100, itch::Quantity{ 50 });

    const auto next_bid{ book.best(itch::Side::BID) };
    REQUIRE(next_bid.has_value());
    CHECK(next_bid->price == itch::Price{ 999800 });
    CHECK(next_bid->quantity == 40);
    CHECK(book.find(itch::Price{ 999900 }).empty());
}

TEST_CASE("Orderbook::remove() deletes the entire remaining order by reference", "[Orderbook]")
{
    itch::Orderbook book{};
    book.add({ 100, itch::Quantity{ 100 }, itch::Price{ 999900 }, itch::Side::BID });
    book.add({ 101, itch::Quantity{ 40 }, itch::Price{ 999800 }, itch::Side::BID });
    book.execute(100, itch::Quantity{ 50 });

    book.remove(100);

    const auto bid{ book.best(itch::Side::BID) };
    REQUIRE(bid.has_value());
    CHECK(bid->price == itch::Price{ 999800 });
    CHECK(bid->quantity == 40);
    CHECK(book.find(itch::Price{ 999900 }).empty());
    CHECK_NOTHROW(book.remove(100));
}

TEST_CASE("Orderbook::replace() transfers the order to a new reference", "[Orderbook]")
{
    itch::Orderbook book{};
    book.add({ 101, itch::Quantity{ 100 }, itch::Price{ 999900 }, itch::Side::BID });

    SECTION("The replacement has the new price and quantity")
    {
        book.replace(101, 102, itch::Quantity{ 40 }, itch::Price{ 1000000 });

        const auto replacement{ book.best(itch::Side::BID) };
        REQUIRE(replacement.has_value());
        CHECK(replacement->price == itch::Price{ 1000000 });
        CHECK(replacement->quantity == 40);
        CHECK(book.find(itch::Price{ 999900 }).empty());

        book.execute(101, itch::Quantity{ 10 });
        book.execute(102, itch::Quantity{ 10 });

        const auto bid{ book.best(itch::Side::BID) };
        REQUIRE(bid.has_value());
        CHECK(bid->price == itch::Price{ 1000000 });
        CHECK(bid->quantity == 30);
    }

    SECTION("A duplicate replacement reference leaves both orders in the book")
    {
        book.add({ 102, itch::Quantity{ 25 }, itch::Price{ 1000100 }, itch::Side::ASK });

        REQUIRE_THROWS_AS(book.replace(101, 102, itch::Quantity{ 40 }, itch::Price{ 1000000 }), std::runtime_error);

        const auto bid{ book.best(itch::Side::BID) };
        const auto ask{ book.best(itch::Side::ASK) };
        REQUIRE(bid.has_value());
        REQUIRE(ask.has_value());
        CHECK(bid->price == itch::Price{ 999900 });
        CHECK(bid->quantity == 100);
        CHECK(ask->price == itch::Price{ 1000100 });
        CHECK(ask->quantity == 25);
    }
}

TEMPLATE_TEST_CASE(
    "Rejected updates and unknown references leave the book intact",
    "[Orderbook]",
    itch::Orderbook,
    itch::SortedVectorOrderbook,
    itch::PriceLadderOrderbook,
    itch::IndexedLadderOrderbook,
    itch::DenseIndexedLadderOrderbook
)
{
    auto book{ make_test_book<TestType>() };
    constexpr itch::Price bid_price{ 999900 };
    constexpr itch::Price ask_price{ 1000001 };
    constexpr itch::Price unused_price{ 999800 };
    constexpr itch::Quantity bid_quantity{ 100 };
    constexpr itch::Quantity ask_quantity{ 50 };

    book.add({ 1, bid_quantity, bid_price, itch::Side::BID });
    book.add({ 2, ask_quantity, ask_price, itch::Side::ASK });

    SECTION("Duplicate adds at the same or another price")
    {
        CHECK_THROWS_WITH(
            book.add({ 1, ask_quantity, bid_price, itch::Side::BID }),
            "Order reference already exists"
        );
        CHECK_THROWS_WITH(
            book.add({ 1, ask_quantity, unused_price, itch::Side::ASK }),
            "Order reference already exists"
        );
    }

    SECTION("Unknown references inside and outside the dense index range")
    {
        for (const itch::OrderReference missing : { 15u, 1000u }) {
            CAPTURE(missing);
            book.execute(missing, bid_quantity);
            book.cancel(missing, bid_quantity);
            book.remove(missing);
            book.replace(missing, 1, ask_quantity, unused_price);
            book.replace(missing, 3, ask_quantity, unused_price);
        }
    }

    SECTION("Excessive execution or cancellation quantities")
    {
        CHECK_THROWS_WITH(book.execute(1, itch::Quantity{ 101 }), "Fill quantity exceeds order quantity");
        CHECK_THROWS_WITH(book.cancel(2, itch::Quantity{ 51 }), "Fill quantity exceeds order quantity");
    }

    SECTION("Replacement with a live reference or the same reference")
    {
        CHECK_THROWS_WITH(book.replace(1, 2, ask_quantity, unused_price), "Replacement order reference already exists");
        CHECK_THROWS_WITH(book.replace(1, 1, ask_quantity, unused_price), "Replacement order reference already exists");
    }

    CHECK((book.best(itch::Side::BID) == itch::Quote{ bid_price, bid_quantity.shares }));
    CHECK((book.best(itch::Side::ASK) == itch::Quote{ ask_price, ask_quantity.shares }));
    CHECK(book.find(unused_price).empty());

    const auto bids{ book.find(bid_price) };
    REQUIRE(bids.size() == 1);
    CHECK(bids.front().quantity == bid_quantity);
    const auto asks{ book.find(ask_price) };
    REQUIRE(asks.size() == 1);
    CHECK(asks.front().quantity == ask_quantity);

    book.remove(1);
    book.remove(2);
    CHECK_FALSE(book.best(itch::Side::BID).has_value());
    CHECK_FALSE(book.best(itch::Side::ASK).has_value());
}

TEST_CASE("A rejected replacement outside the dense index keeps the old order", "[Orderbook]")
{
    itch::DenseIndexedLadderOrderbook book{ 2 };
    constexpr itch::Price price{ 999900 };
    constexpr itch::Quantity quantity{ 10 };
    book.add({ 1, quantity, price, itch::Side::BID });

    CHECK_THROWS_AS(book.replace(1, 2, quantity, price), std::out_of_range);
    CHECK((book.best(itch::Side::BID) == itch::Quote{ price, quantity.shares }));
    book.remove(1);
    CHECK_FALSE(book.best(itch::Side::BID).has_value());
}

TEST_CASE("All books report quote quantities above the per-order limit", "[Orderbook]")
{
    const auto check_quote = [](auto&& book) {
        constexpr itch::Price price{ 999900 };
        constexpr itch::Quantity max_order_quantity{ std::numeric_limits<std::uint32_t>::max() };
        constexpr itch::LevelQuantity total{ itch::LevelQuantity{ max_order_quantity.shares } + 100 };

        book.add({ 0, max_order_quantity, price, itch::Side::BID });
        book.add({ 1, itch::Quantity{ 100 }, price, itch::Side::BID });

        CHECK((book.best(itch::Side::BID) == itch::Quote{ price, total }));

        book.execute(1, itch::Quantity{ 25 });

        CHECK((book.best(itch::Side::BID) == itch::Quote{ price, total - 25 }));
    };

    check_quote(itch::Orderbook{});
    check_quote(itch::SortedVectorOrderbook{});
    check_quote(itch::PriceLadderOrderbook{});
    check_quote(itch::IndexedLadderOrderbook{});
    check_quote(itch::DenseIndexedLadderOrderbook{ 2 });
}

namespace {

void compare_books(const std::span<const itch::OrderEvent> events, const std::span<const itch::Price> prices)
{
    itch::Orderbook map;
    itch::SortedVectorOrderbook sorted_vector;
    itch::PriceLadderOrderbook ladder;
    itch::IndexedLadderOrderbook indexed_ladder;
    std::vector<itch::OrderEvent> dense_events(events.begin(), events.end());
    itch::DenseIndexedLadderOrderbook dense_ladder{ itch::remap_order_references(dense_events) };

    const auto order_fields = [](const itch::Order& order) {
        return std::tie(order.id, order.quantity, order.price, order.side);
    };
    const auto order_fields_without_reference = [](const itch::Order& order) {
        return std::tie(order.quantity, order.price, order.side);
    };

    for (std::size_t index{}; index < events.size(); ++index) {
        CAPTURE(index);
        itch::apply_order_event(events[index], map);
        itch::apply_order_event(events[index], sorted_vector);
        itch::apply_order_event(events[index], ladder);
        itch::apply_order_event(events[index], indexed_ladder);
        itch::apply_order_event(dense_events[index], dense_ladder);

        CHECK(sorted_vector.best(itch::Side::BID) == map.best(itch::Side::BID));
        CHECK(sorted_vector.best(itch::Side::ASK) == map.best(itch::Side::ASK));
        CHECK(ladder.best(itch::Side::BID) == map.best(itch::Side::BID));
        CHECK(ladder.best(itch::Side::ASK) == map.best(itch::Side::ASK));
        CHECK(indexed_ladder.best(itch::Side::BID) == map.best(itch::Side::BID));
        CHECK(indexed_ladder.best(itch::Side::ASK) == map.best(itch::Side::ASK));
        CHECK(dense_ladder.best(itch::Side::BID) == map.best(itch::Side::BID));
        CHECK(dense_ladder.best(itch::Side::ASK) == map.best(itch::Side::ASK));

        for (const auto price : prices) {
            CAPTURE(price);
            CHECK(std::ranges::equal(sorted_vector.find(price), map.find(price), {}, order_fields, order_fields));
            CHECK(std::ranges::equal(ladder.find(price), map.find(price), {}, order_fields, order_fields));
            CHECK(std::ranges::equal(indexed_ladder.find(price), map.find(price), {}, order_fields, order_fields));
            CHECK(std::ranges::equal(
                dense_ladder.find(price), map.find(price), {}, order_fields_without_reference, order_fields_without_reference
            ));
        }
    }
}

} // namespace

TEST_CASE("All books agree after every order event", "[Orderbook]")
{
    constexpr std::array<itch::OrderEvent, 20> events{
        itch::Order{ 101, itch::Quantity{ 100 }, itch::Price{ 100 }, itch::Side::BID },
        itch::Order{ 102, itch::Quantity{ 40 }, itch::Price{ 96 }, itch::Side::BID },
        itch::Order{ 103, itch::Quantity{ 30 }, itch::Price{ 98 }, itch::Side::BID },
        itch::Order{ 104, itch::Quantity{ 20 }, itch::Price{ 102 }, itch::Side::BID },
        itch::Order{ 105, itch::Quantity{ 25 }, itch::Price{ 100 }, itch::Side::BID },
        itch::Order{ 201, itch::Quantity{ 70 }, itch::Price{ 110 }, itch::Side::ASK },
        itch::Order{ 202, itch::Quantity{ 50 }, itch::Price{ 108 }, itch::Side::ASK },
        itch::Order{ 203, itch::Quantity{ 40 }, itch::Price{ 112 }, itch::Side::ASK },
        itch::OrderExecuted{ { 101, itch::Quantity{ 30 } } },
        itch::OrderCanceled{ { 202, itch::Quantity{ 10 } } },
        itch::OrderDeleted{ 104 },
        itch::OrderReplacement{ 103, 106, itch::Quantity{ 15 }, itch::Price{ 98 } },
        itch::OrderReplacement{ 201, 204, itch::Quantity{ 35 }, itch::Price{ 109 } },
        itch::OrderExecuted{ { 202, itch::Quantity{ 40 } } },
        itch::OrderDeleted{ 106 },
        itch::OrderDeleted{ 102 },
        itch::OrderDeleted{ 105 },
        itch::OrderExecuted{ { 101, itch::Quantity{ 70 } } },
        itch::OrderDeleted{ 203 },
        itch::OrderDeleted{ 204 }
    };

    std::array<itch::Price, 17> prices{};
    for (std::uint32_t index{}; index < prices.size(); ++index) {
        prices[index] = itch::Price{ 96 + index };
    }
    compare_books(events, prices);
}

TEST_CASE("Randomized books match the map after every event", "[Orderbook]")
{
    constexpr std::array prices{
        itch::Price{ 100 }, itch::Price{ 101 }, itch::Price{ 200 }, itch::Price{ 409'500 },
        itch::Price{ 409'600 }, itch::Price{ 4'999'900 }, itch::Price{ 5'000'000 }, itch::Price{ 5'000'001 }
    };
    for (const auto seed : { 17u, 243u, 941u }) {
        CAPTURE(seed);
        std::mt19937 random{ seed };
        std::vector<itch::Order> resting;
        std::vector<itch::OrderEvent> events;
        itch::OrderReference next{ 1 };
        for (int step{}; step < 1500; ++step) {
            const auto operation{ random() % 6 };
            const auto shares{ itch::Quantity{ static_cast<std::uint32_t>(random() % 100 + 1) } };
            const auto price{ prices[random() % prices.size()] };
            if (resting.empty() || operation == 0) {
                const itch::Order order{ next++, shares, price, random() % 2 == 0 ? itch::Side::BID : itch::Side::ASK };
                events.push_back(order);
                resting.push_back(order);
                continue;
            }

            const auto index{ random() % resting.size() };
            auto& order{ resting[index] };
            if (operation == 1) {
                events.push_back(itch::OrderReplacement{ order.id, next, shares, price });
                order = { next++, shares, price, order.side };
            } else if (operation == 2) {
                events.push_back(itch::OrderDeleted{ order.id });
                resting[index] = resting.back();
                resting.pop_back();
            } else if (operation == 3) {
                events.push_back(itch::OrderDeleted{ next + 1'000'000 });
            } else {
                const auto reduction{ std::min(shares, order.quantity) };
                const itch::OrderQuantityChange change{ order.id, reduction };
                events.push_back(operation == 4 ? itch::OrderEvent{ itch::OrderExecuted{ change } }
                                                : itch::OrderEvent{ itch::OrderCanceled{ change } });
                order.quantity.shares -= reduction.shares;
                if (order.quantity.shares == 0) {
                    resting[index] = resting.back();
                    resting.pop_back();
                }
            }
        }
        compare_books(events, prices);
    }
}

TEST_CASE("The price ladder keeps the best quotes across bitmap words and its ordered fallback", "[Orderbook]")
{
    constexpr itch::Price last_before_summary_boundary{ 409'500 };
    constexpr itch::Price first_after_summary_boundary{ 409'600 };
    constexpr std::array<itch::OrderEvent, 26> events{
        itch::Order{ 1, itch::Quantity{ 50 }, itch::Price{ 0 }, itch::Side::BID },
        itch::Order{ 2, itch::Quantity{ 60 }, itch::Price{ 6300 }, itch::Side::BID },
        itch::Order{ 3, itch::Quantity{ 70 }, itch::Price{ 6400 }, itch::Side::BID },
        itch::Order{ 4, itch::Quantity{ 80 }, itch::Price{ 6401 }, itch::Side::BID },
        itch::Order{ 5, itch::Quantity{ 90 }, itch::Price{ 12900 }, itch::Side::BID },
        itch::Order{ 6, itch::Quantity{ 40 }, itch::Price{ 12901 }, itch::Side::ASK },
        itch::Order{ 7, itch::Quantity{ 45 }, itch::Price{ 13000 }, itch::Side::ASK },
        itch::Order{ 8, itch::Quantity{ 55 }, itch::Price{ 5'000'000 }, itch::Side::ASK },
        itch::Order{ 9, itch::Quantity{ 65 }, itch::Price{ 5'000'100 }, itch::Side::ASK },
        itch::Order{ 11, itch::Quantity{ 10 }, last_before_summary_boundary, itch::Side::BID },
        itch::Order{ 12, itch::Quantity{ 20 }, first_after_summary_boundary, itch::Side::BID },
        itch::Order{ 13, itch::Quantity{ 30 }, itch::Price{ 409'700 }, itch::Side::BID },
        itch::OrderDeleted{ 13 },
        itch::OrderDeleted{ 12 },
        itch::Order{ 14, itch::Quantity{ 40 }, first_after_summary_boundary, itch::Side::BID },
        itch::OrderDeleted{ 11 },
        itch::OrderDeleted{ 14 },
        itch::OrderDeleted{ 5 },
        itch::OrderDeleted{ 4 },
        itch::OrderReplacement{ 3, 10, itch::Quantity{ 25 }, itch::Price{ 6450 } },
        itch::OrderDeleted{ 10 },
        itch::OrderDeleted{ 6 },
        itch::OrderDeleted{ 7 },
        itch::OrderExecuted{ { 8, itch::Quantity{ 55 } } },
        itch::OrderDeleted{ 9 },
        itch::OrderDeleted{ 2 }
    };

    itch::Orderbook map;
    itch::PriceLadderOrderbook ladder;
    itch::IndexedLadderOrderbook indexed_ladder;

    for (std::size_t index{}; index < events.size(); ++index) {
        CAPTURE(index);
        itch::apply_order_event(events[index], map);
        itch::apply_order_event(events[index], ladder);
        itch::apply_order_event(events[index], indexed_ladder);

        CHECK(ladder.best(itch::Side::BID) == map.best(itch::Side::BID));
        CHECK(ladder.best(itch::Side::ASK) == map.best(itch::Side::ASK));
        CHECK(indexed_ladder.best(itch::Side::BID) == map.best(itch::Side::BID));
        CHECK(indexed_ladder.best(itch::Side::ASK) == map.best(itch::Side::ASK));
    }

    CHECK((ladder.best(itch::Side::BID) == itch::Quote{ itch::Price{ 0 }, 50 }));
    CHECK_FALSE(ladder.best(itch::Side::ASK).has_value());
}

TEST_CASE("A shifted ladder window includes both endpoints on the cent grid", "[Orderbook]")
{
    constexpr itch::LadderWindow window{ itch::Price{ 16'000'000 } };
    CHECK(window.slot_for(window.min_price()) == std::size_t{ 0 });
    CHECK(window.slot_for(window.max_price()) == itch::LadderWindow::slot_count - 1);
    CHECK_FALSE(window.slot_for(itch::Price{ 15'999'900 }));
    CHECK_FALSE(window.slot_for(itch::Price{ 16'000'001 }));
    CHECK_FALSE(window.slot_for(itch::Price{ 21'000'100 }));
    CHECK_THROWS_AS(itch::LadderWindow{ itch::Price{ 1 } }, std::invalid_argument);
    CHECK_THROWS_AS(itch::LadderWindow{ itch::Price{ 4'294'000'000 } }, std::invalid_argument);
}

TEST_CASE("Shifted ladder books agree with the map across the grid and fallback", "[Orderbook]")
{
    constexpr itch::LadderWindow window{ itch::Price{ 16'000'000 } };
    constexpr std::array<itch::OrderEvent, 10> events{
        itch::Order{ 1, itch::Quantity{ 10 }, window.min_price(), itch::Side::BID },
        itch::Order{ 2, itch::Quantity{ 20 }, itch::Price{ 21'000'100 }, itch::Side::BID },
        itch::Order{ 3, itch::Quantity{ 30 }, window.max_price(), itch::Side::ASK },
        itch::Order{ 4, itch::Quantity{ 40 }, itch::Price{ 15'999'900 }, itch::Side::ASK },
        itch::OrderReplacement{ 2, 5, itch::Quantity{ 25 }, itch::Price{ 20'000'000 } },
        itch::OrderReplacement{ 4, 6, itch::Quantity{ 35 }, itch::Price{ 20'000'001 } },
        itch::OrderExecuted{ { 5, itch::Quantity{ 25 } } },
        itch::OrderDeleted{ 6 },
        itch::OrderDeleted{ 1 },
        itch::OrderDeleted{ 3 }
    };

    itch::Orderbook map;
    itch::PriceLadderOrderbook ladder{ window };
    itch::IndexedLadderOrderbook indexed{ window };
    auto dense_events{ events };
    itch::DenseIndexedLadderOrderbook dense{ itch::remap_order_references(dense_events), window };

    for (std::size_t index{}; index < events.size(); ++index) {
        CAPTURE(index);
        itch::apply_order_event(events[index], map);
        itch::apply_order_event(events[index], ladder);
        itch::apply_order_event(events[index], indexed);
        itch::apply_order_event(dense_events[index], dense);

        for (const auto side : { itch::Side::BID, itch::Side::ASK }) {
            const auto expected{ map.best(side) };
            CHECK(ladder.best(side) == expected);
            CHECK(indexed.best(side) == expected);
            CHECK(dense.best(side) == expected);
        }
    }
}

TEST_CASE("The indexed ladder preserves FIFO order through index growth and slot reuse", "[Orderbook]")
{
    constexpr itch::Price price{ 999900 };
    constexpr itch::Price fallback_price{ 999901 };
    std::vector<itch::OrderReference> references{ 0, std::numeric_limits<itch::OrderReference>::max() };

    for (itch::OrderReference index{ 1 }; index <= 512; ++index) {
        references.push_back(index << 32);
    }

    itch::Orderbook map;
    itch::IndexedLadderOrderbook indexed;

    for (const auto reference : references) {
        map.add({ reference, itch::Quantity{ 10 }, price, itch::Side::BID });
        indexed.add({ reference, itch::Quantity{ 10 }, price, itch::Side::BID });
    }
    for (std::size_t index{}; index < references.size(); index += 2) {
        map.remove(references[index]);
        indexed.remove(references[index]);
    }
    for (std::size_t index{ 1 }; index < references.size(); index += 2) {
        const auto price_after_replace{ index % 4 == 1 ? price : fallback_price };
        map.replace(references[index], index, itch::Quantity{ 25 }, price_after_replace);
        indexed.replace(references[index], index, itch::Quantity{ 25 }, price_after_replace);
    }

    CHECK_THROWS_WITH(indexed.replace(1, 3, itch::Quantity{ 10 }, price), "Replacement order reference already exists");
    CHECK_THROWS_WITH(indexed.execute(1, itch::Quantity{ 26 }), "Fill quantity exceeds order quantity");

    const auto order_fields = [](const itch::Order& order) {
        return std::tie(order.id, order.quantity, order.price, order.side);
    };
    CHECK(std::ranges::equal(indexed.find(price), map.find(price), {}, order_fields, order_fields));
    CHECK(std::ranges::equal(indexed.find(fallback_price), map.find(fallback_price), {}, order_fields, order_fields));
    CHECK(indexed.best(itch::Side::BID) == map.best(itch::Side::BID));
    CHECK_FALSE(indexed.best(itch::Side::ASK).has_value());

    auto& same_book{ indexed };
    indexed = std::move(same_book);
    CHECK(indexed.best(itch::Side::BID) == map.best(itch::Side::BID));

    const itch::IndexedLadderOrderbook moved{ std::move(indexed) };
    indexed.add({ 1, itch::Quantity{ 5 }, price, itch::Side::BID });
    CHECK((indexed.best(itch::Side::BID) == itch::Quote{ price, 5 }));
    CHECK(moved.best(itch::Side::BID) == map.best(itch::Side::BID));
}

TEMPLATE_TEST_CASE(
    "Copied and moved books keep independent quotes at price-grid boundaries",
    "[Orderbook]",
    itch::Orderbook,
    itch::SortedVectorOrderbook,
    itch::PriceLadderOrderbook,
    itch::IndexedLadderOrderbook,
    itch::DenseIndexedLadderOrderbook
)
{
    constexpr itch::Price grid_price{ 5'000'000 };
    constexpr itch::Price fallback_price{ 5'000'001 };
    auto original{ make_test_book<TestType>() };
    original.add({ 1, itch::Quantity{ 10 }, grid_price, itch::Side::BID });
    original.add({ 2, itch::Quantity{ 20 }, fallback_price, itch::Side::ASK });
    original.add({ 3, itch::Quantity{ 30 }, fallback_price, itch::Side::ASK });
    original.remove(3);

    TestType copied{ original };
    auto assigned{ make_test_book<TestType>() };
    assigned = original;
    original.remove(1);
    original.remove(2);

    TestType moved{ std::move(copied) };
    moved.execute(1, itch::Quantity{ 4 });
    moved.remove(2);
    CHECK((moved.best(itch::Side::BID) == itch::Quote{ grid_price, 6 }));
    CHECK_FALSE(moved.best(itch::Side::ASK).has_value());
    CHECK_FALSE(original.best(itch::Side::BID).has_value());

    moved = std::move(assigned);
    moved.cancel(2, itch::Quantity{ 5 });
    CHECK((moved.best(itch::Side::BID) == itch::Quote{ grid_price, 10 }));
    CHECK((moved.best(itch::Side::ASK) == itch::Quote{ fallback_price, 15 }));

    for (auto* source : { &copied, &assigned }) {
        CHECK_FALSE(source->best(itch::Side::BID).has_value());
        CHECK_FALSE(source->best(itch::Side::ASK).has_value());
        CHECK(source->find(grid_price).empty());
        CHECK(source->find(fallback_price).empty());
        CHECK_NOTHROW(source->execute(1, itch::Quantity{ 1 }));
        CHECK_NOTHROW(source->cancel(2, itch::Quantity{ 1 }));
        CHECK_NOTHROW(source->remove(2));
        CHECK_NOTHROW(source->replace(1, 2, itch::Quantity{ 1 }, fallback_price));

        const TestType empty_copy{ *source };
        CHECK_FALSE(empty_copy.best(itch::Side::BID).has_value());

        const itch::Order new_order{ 1, itch::Quantity{ 40 }, itch::Price{ 4'999'900 }, itch::Side::BID };
        if constexpr (std::same_as<TestType, itch::DenseIndexedLadderOrderbook>) {
            CHECK_THROWS_AS(source->add(new_order), std::out_of_range);
            *source = make_test_book<TestType>();
        }

        source->add(new_order);
        CHECK((source->best(itch::Side::BID) == itch::Quote{ new_order.price, 40 }));
        source->remove(new_order.id);
        CHECK(source->find(new_order.price).empty());
        CHECK_FALSE(source->best(itch::Side::BID).has_value());
    }

    CHECK((moved.best(itch::Side::BID) == itch::Quote{ grid_price, 10 }));
    CHECK((moved.best(itch::Side::ASK) == itch::Quote{ fallback_price, 15 }));
}
