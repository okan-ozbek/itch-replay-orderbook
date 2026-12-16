//
// Created by Okan Özbek on 11/12/2026.
//

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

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

} // namespace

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

    itch::Orderbook map;
    itch::SortedVectorOrderbook sorted_vector;
    itch::PriceLadderOrderbook ladder;
    itch::IndexedLadderOrderbook indexed_ladder;
    auto dense_events{ events };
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

        for (std::uint32_t units{ 96 }; units <= 112; ++units) {
            const itch::Price price{ units };
            CAPTURE(price);
            CHECK(std::ranges::equal(sorted_vector.find(price), map.find(price), {}, order_fields, order_fields));
            CHECK(std::ranges::equal(ladder.find(price), map.find(price), {}, order_fields, order_fields));
            CHECK(std::ranges::equal(indexed_ladder.find(price), map.find(price), {}, order_fields, order_fields));
            CHECK(std::ranges::equal(
                dense_ladder.find(price), map.find(price), {}, order_fields_without_reference, order_fields_without_reference
            ));
        }
    }

    CHECK_FALSE(sorted_vector.best(itch::Side::BID).has_value());
    CHECK_FALSE(sorted_vector.best(itch::Side::ASK).has_value());
}

TEST_CASE("The price ladder keeps the best quotes across bitmap words and its ordered fallback", "[Orderbook]")
{
    constexpr std::array<itch::OrderEvent, 18> events{
        itch::Order{ 1, itch::Quantity{ 50 }, itch::Price{ 0 }, itch::Side::BID },
        itch::Order{ 2, itch::Quantity{ 60 }, itch::Price{ 6300 }, itch::Side::BID },
        itch::Order{ 3, itch::Quantity{ 70 }, itch::Price{ 6400 }, itch::Side::BID },
        itch::Order{ 4, itch::Quantity{ 80 }, itch::Price{ 6401 }, itch::Side::BID },
        itch::Order{ 5, itch::Quantity{ 90 }, itch::Price{ 12900 }, itch::Side::BID },
        itch::Order{ 6, itch::Quantity{ 40 }, itch::Price{ 12901 }, itch::Side::ASK },
        itch::Order{ 7, itch::Quantity{ 45 }, itch::Price{ 13000 }, itch::Side::ASK },
        itch::Order{ 8, itch::Quantity{ 55 }, itch::Price{ 5'000'000 }, itch::Side::ASK },
        itch::Order{ 9, itch::Quantity{ 65 }, itch::Price{ 5'000'100 }, itch::Side::ASK },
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

    for (std::size_t index{}; index < events.size(); ++index) {
        CAPTURE(index);
        itch::apply_order_event(events[index], map);
        itch::apply_order_event(events[index], ladder);

        CHECK(ladder.best(itch::Side::BID) == map.best(itch::Side::BID));
        CHECK(ladder.best(itch::Side::ASK) == map.best(itch::Side::ASK));
    }

    CHECK((ladder.best(itch::Side::BID) == itch::Quote{ itch::Price{ 0 }, 50 }));
    CHECK_FALSE(ladder.best(itch::Side::ASK).has_value());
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
}

TEST_CASE("Indexed book copies own their cached grid and fallback levels", "[Orderbook]")
{
    constexpr itch::Price grid_price{ 999900 };
    constexpr itch::Price fallback_price{ 999901 };
    itch::IndexedLadderOrderbook original;
    original.add({ 1, itch::Quantity{ 10 }, grid_price, itch::Side::BID });
    original.add({ 2, itch::Quantity{ 20 }, fallback_price, itch::Side::ASK });
    original.add({ 3, itch::Quantity{ 30 }, fallback_price, itch::Side::ASK });
    original.remove(3);

    itch::IndexedLadderOrderbook copied{ original };
    itch::IndexedLadderOrderbook assigned;
    assigned = original;
    original.remove(1);
    original.remove(2);

    itch::IndexedLadderOrderbook moved{ std::move(copied) };
    moved.execute(1, itch::Quantity{ 4 });
    moved.remove(2);
    CHECK((moved.best(itch::Side::BID) == itch::Quote{ grid_price, 6 }));
    CHECK_FALSE(moved.best(itch::Side::ASK).has_value());
    CHECK_FALSE(original.best(itch::Side::BID).has_value());

    moved = std::move(assigned);
    moved.cancel(2, itch::Quantity{ 5 });
    CHECK((moved.best(itch::Side::BID) == itch::Quote{ grid_price, 10 }));
    CHECK((moved.best(itch::Side::ASK) == itch::Quote{ fallback_price, 15 }));
}
