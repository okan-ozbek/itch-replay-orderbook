//
// Created by Okan Özbek on 11/12/2026.
//

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include <itch/orderbook/indexed_orderbook.h>
#include <itch/orderbook/order_event.h>
#include <itch/orderbook/orderbook.h>

TEST_CASE("Orderbook::add() should add the right amount to the given side", "[Orderbook]")
{
    Orderbook  book{};

    SECTION("Add BID")
    {
        book.add({ 100, 100, 999900, Side::BID });
        book.add({ 101, 200, 999800, Side::BID });
        book.add({ 102, 25, 999900, Side::BID });

        const auto value{ book.best(Side::BID) };

        REQUIRE(value->first == 999900);
        REQUIRE(value->second == 125);
    }

    SECTION("Add ASK")
    {
        book.add({ 103, 80, 1000200, Side::ASK });
        book.add({ 104, 40, 1000100, Side::ASK });

        const auto value{ book.best(Side::ASK) };

        REQUIRE(value->first == 1000100);
        REQUIRE(value->second == 40);
    }
}

TEST_CASE("Orderbook::best() should return the best price and quantity for the given side", "[Orderbook]")
{
    Orderbook book{};

    SECTION("Empty best")
    {
        const auto best_bid{ book.best(Side::BID) };
        const auto best_ask{ book.best(Side::ASK) };

        REQUIRE(!best_bid.has_value());
        REQUIRE(!best_ask.has_value());
    }

    SECTION("Best BID")
    {
        book.add({ 100, 100, 999900, Side::BID });
        book.add({ 101, 200, 999800, Side::BID });
        book.add({ 102, 25, 999900, Side::BID });

        const auto value{ book.best(Side::BID) };

        REQUIRE(value->first == 999900);
        REQUIRE(value->second == 125);
    }

    SECTION("Best ASK")
    {
        book.add({ 103, 80, 1000200, Side::ASK });
        book.add({ 104, 40, 1000100, Side::ASK });

        const auto value{ book.best(Side::ASK) };

        REQUIRE(value->first == 1000100);
        REQUIRE(value->second == 40);
    }

    SECTION("Empty best BID after full execution")
    {
        book.add({ 100, 125, 999900, Side::BID });

        book.execute(100, 70);

        const auto value{ book.best(Side::BID) };

        REQUIRE(value.has_value());
        REQUIRE(value->first == 999900);
        REQUIRE(value->second == 55);

        book.execute(100, 55);

        REQUIRE_FALSE(book.best(Side::BID).has_value());
    }
}

TEST_CASE("Orderbook::execute() should remove orders when filled", "[Orderbook]")
{
    SECTION("Execute BID")
    {
        Orderbook book{};

        book.add({ 100, 100, 999900, Side::BID });
        book.add({ 101, 200, 999800, Side::BID });
        book.add({ 102, 25, 999900, Side::BID });

        book.execute(100, 100);

        const auto value{ book.best(Side::BID) };

        REQUIRE(value->first == 999900);
        REQUIRE(value->second == 25);
    }

    SECTION("Partial execute should lower quantity")
    {
        Orderbook  book{};

        book.add({ 100, 100, 999900, Side::BID });
        book.add({ 101, 200, 999800, Side::BID });
        book.add({ 102, 25, 999900, Side::BID });

        book.execute(100, 50);

        const auto value{ book.best(Side::BID) };

        REQUIRE(value->first == 999900);
        REQUIRE(value->second == 75);
    }
}

TEST_CASE("Orderbook::cancel() reduces resting quantity and removes empty price levels", "[Orderbook]")
{
    Orderbook book{};
    book.add({ 100, 100, 999900, Side::BID });
    book.add({ 101, 40, 999800, Side::BID });

    book.execute(100, 30);
    book.cancel(100, 20);

    const auto partial_bid{ book.best(Side::BID) };
    REQUIRE(partial_bid.has_value());
    CHECK(partial_bid->first == 999900);
    CHECK(partial_bid->second == 50);

    REQUIRE_THROWS_AS(book.cancel(100, 51), std::runtime_error);
    book.cancel(100, 50);

    const auto next_bid{ book.best(Side::BID) };
    REQUIRE(next_bid.has_value());
    CHECK(next_bid->first == 999800);
    CHECK(next_bid->second == 40);
    CHECK(book.find(999900).empty());
}

TEST_CASE("Orderbook::remove() deletes the entire remaining order by reference", "[Orderbook]")
{
    Orderbook book{};
    book.add({ 100, 100, 999900, Side::BID });
    book.add({ 101, 40, 999800, Side::BID });
    book.execute(100, 50);

    book.remove(100);

    const auto bid{ book.best(Side::BID) };
    REQUIRE(bid.has_value());
    CHECK(bid->first == 999800);
    CHECK(bid->second == 40);
    CHECK(book.find(999900).empty());
    CHECK_NOTHROW(book.remove(100));
}

TEST_CASE("Orderbook::replace() transfers the order to a new reference", "[Orderbook]")
{
    Orderbook book{};
    book.add({ 101, 100, 999900, Side::BID });

    SECTION("The replacement has the new price and quantity")
    {
        book.replace(101, 102, 40, 1000000);

        const auto replacement{ book.best(Side::BID) };
        REQUIRE(replacement.has_value());
        CHECK(replacement->first == 1000000);
        CHECK(replacement->second == 40);
        CHECK(book.find(999900).empty());

        book.execute(101, 10);
        book.execute(102, 10);

        const auto bid{ book.best(Side::BID) };
        REQUIRE(bid.has_value());
        CHECK(bid->first == 1000000);
        CHECK(bid->second == 30);
    }

    SECTION("A duplicate replacement reference leaves both orders in the book")
    {
        book.add({ 102, 25, 1000100, Side::ASK });

        REQUIRE_THROWS_AS(book.replace(101, 102, 40, 1000000), std::runtime_error);

        const auto bid{ book.best(Side::BID) };
        const auto ask{ book.best(Side::ASK) };
        REQUIRE(bid.has_value());
        REQUIRE(ask.has_value());
        CHECK(bid->first == 999900);
        CHECK(bid->second == 100);
        CHECK(ask->first == 1000100);
        CHECK(ask->second == 25);
    }
}

TEST_CASE("All books agree after every order event", "[Orderbook]")
{
    constexpr std::array<itch::OrderEvent, 20> events{
        Order{ 101, 100, 100, Side::BID },
        Order{ 102, 40, 96, Side::BID },
        Order{ 103, 30, 98, Side::BID },
        Order{ 104, 20, 102, Side::BID },
        Order{ 105, 25, 100, Side::BID },
        Order{ 201, 70, 110, Side::ASK },
        Order{ 202, 50, 108, Side::ASK },
        Order{ 203, 40, 112, Side::ASK },
        itch::OrderExecuted{ { 101, 30 } },
        itch::OrderCanceled{ { 202, 10 } },
        itch::OrderDeleted{ 104 },
        OrderReplacement{ 103, 106, 15, 98 },
        OrderReplacement{ 201, 204, 35, 109 },
        itch::OrderExecuted{ { 202, 40 } },
        itch::OrderDeleted{ 106 },
        itch::OrderDeleted{ 102 },
        itch::OrderDeleted{ 105 },
        itch::OrderExecuted{ { 101, 70 } },
        itch::OrderDeleted{ 203 },
        itch::OrderDeleted{ 204 }
    };

    Orderbook map;
    SortedVectorOrderbook sorted_vector;
    PriceLadderOrderbook ladder;
    IndexedLadderOrderbook indexed_ladder;
    auto dense_events{ events };
    DenseIndexedLadderOrderbook dense_ladder{ itch::remap_order_references(dense_events) };

    const auto order_fields = [](const Order& order) {
        return std::tie(order.id, order.quantity, order.price, order.side);
    };
    const auto order_fields_without_reference = [](const Order& order) {
        return std::tie(order.quantity, order.price, order.side);
    };

    for (std::size_t index{}; index < events.size(); ++index) {
        CAPTURE(index);
        itch::apply_order_event(events[index], map);
        itch::apply_order_event(events[index], sorted_vector);
        itch::apply_order_event(events[index], ladder);
        itch::apply_order_event(events[index], indexed_ladder);
        itch::apply_order_event(dense_events[index], dense_ladder);

        CHECK(sorted_vector.best(Side::BID) == map.best(Side::BID));
        CHECK(sorted_vector.best(Side::ASK) == map.best(Side::ASK));
        CHECK(ladder.best(Side::BID) == map.best(Side::BID));
        CHECK(ladder.best(Side::ASK) == map.best(Side::ASK));
        CHECK(indexed_ladder.best(Side::BID) == map.best(Side::BID));
        CHECK(indexed_ladder.best(Side::ASK) == map.best(Side::ASK));
        CHECK(dense_ladder.best(Side::BID) == map.best(Side::BID));
        CHECK(dense_ladder.best(Side::ASK) == map.best(Side::ASK));

        for (Price price{ 96 }; price <= 112; ++price) {
            CAPTURE(price);
            CHECK(std::ranges::equal(sorted_vector.find(price), map.find(price), {}, order_fields, order_fields));
            CHECK(std::ranges::equal(ladder.find(price), map.find(price), {}, order_fields, order_fields));
            CHECK(std::ranges::equal(indexed_ladder.find(price), map.find(price), {}, order_fields, order_fields));
            CHECK(std::ranges::equal(
                dense_ladder.find(price), map.find(price), {}, order_fields_without_reference, order_fields_without_reference
            ));
        }
    }

    CHECK_FALSE(sorted_vector.best(Side::BID).has_value());
    CHECK_FALSE(sorted_vector.best(Side::ASK).has_value());
}

TEST_CASE("The price ladder keeps the best quotes across bitmap words and its ordered fallback", "[Orderbook]")
{
    constexpr std::array<itch::OrderEvent, 18> events{
        Order{ 1, 50, 0, Side::BID },
        Order{ 2, 60, 6300, Side::BID },
        Order{ 3, 70, 6400, Side::BID },
        Order{ 4, 80, 6401, Side::BID },
        Order{ 5, 90, 12900, Side::BID },
        Order{ 6, 40, 12901, Side::ASK },
        Order{ 7, 45, 13000, Side::ASK },
        Order{ 8, 55, 5'000'000, Side::ASK },
        Order{ 9, 65, 5'000'100, Side::ASK },
        itch::OrderDeleted{ 5 },
        itch::OrderDeleted{ 4 },
        OrderReplacement{ 3, 10, 25, 6450 },
        itch::OrderDeleted{ 10 },
        itch::OrderDeleted{ 6 },
        itch::OrderDeleted{ 7 },
        itch::OrderExecuted{ { 8, 55 } },
        itch::OrderDeleted{ 9 },
        itch::OrderDeleted{ 2 }
    };

    Orderbook map;
    PriceLadderOrderbook ladder;

    for (std::size_t index{}; index < events.size(); ++index) {
        CAPTURE(index);
        itch::apply_order_event(events[index], map);
        itch::apply_order_event(events[index], ladder);

        CHECK(ladder.best(Side::BID) == map.best(Side::BID));
        CHECK(ladder.best(Side::ASK) == map.best(Side::ASK));
    }

    CHECK((ladder.best(Side::BID) == BestQuote{ { 0, 50 } }));
    CHECK_FALSE(ladder.best(Side::ASK).has_value());
}

TEST_CASE("The indexed ladder preserves FIFO order through index growth and slot reuse", "[Orderbook]")
{
    constexpr Price price{ 999900 };
    constexpr Price fallback_price{ 999901 };
    std::vector<OrderReference> references{ 0, std::numeric_limits<OrderReference>::max() };

    for (OrderReference index{ 1 }; index <= 512; ++index) {
        references.push_back(index << 32);
    }

    Orderbook map;
    IndexedLadderOrderbook indexed;

    for (const auto reference : references) {
        map.add({ reference, 10, price, Side::BID });
        indexed.add({ reference, 10, price, Side::BID });
    }
    for (std::size_t index{}; index < references.size(); index += 2) {
        map.remove(references[index]);
        indexed.remove(references[index]);
    }
    for (std::size_t index{ 1 }; index < references.size(); index += 2) {
        const auto price_after_replace{ index % 4 == 1 ? price : fallback_price };
        map.replace(references[index], index, 25, price_after_replace);
        indexed.replace(references[index], index, 25, price_after_replace);
    }

    CHECK_THROWS_WITH(indexed.replace(1, 3, 10, price), "Replacement order reference already exists");
    CHECK_THROWS_WITH(indexed.execute(1, 26), "Fill quantity exceeds order quantity");

    const auto order_fields = [](const Order& order) {
        return std::tie(order.id, order.quantity, order.price, order.side);
    };
    CHECK(std::ranges::equal(indexed.find(price), map.find(price), {}, order_fields, order_fields));
    CHECK(std::ranges::equal(indexed.find(fallback_price), map.find(fallback_price), {}, order_fields, order_fields));
    CHECK(indexed.best(Side::BID) == map.best(Side::BID));
    CHECK_FALSE(indexed.best(Side::ASK).has_value());
}

TEST_CASE("Indexed book copies own their cached grid and fallback levels", "[Orderbook]")
{
    constexpr Price grid_price{ 999900 };
    constexpr Price fallback_price{ 999901 };
    IndexedLadderOrderbook original;
    original.add({ 1, 10, grid_price, Side::BID });
    original.add({ 2, 20, fallback_price, Side::ASK });
    original.add({ 3, 30, fallback_price, Side::ASK });
    original.remove(3);

    IndexedLadderOrderbook copied{ original };
    IndexedLadderOrderbook assigned;
    assigned = original;
    original.remove(1);
    original.remove(2);

    IndexedLadderOrderbook moved{ std::move(copied) };
    moved.execute(1, 4);
    moved.remove(2);
    CHECK((moved.best(Side::BID) == BestQuote{ { grid_price, 6 } }));
    CHECK_FALSE(moved.best(Side::ASK).has_value());
    CHECK_FALSE(original.best(Side::BID).has_value());

    moved = std::move(assigned);
    moved.cancel(2, 5);
    CHECK((moved.best(Side::BID) == BestQuote{ { grid_price, 10 } }));
    CHECK((moved.best(Side::ASK) == BestQuote{ { fallback_price, 15 } }));
}
