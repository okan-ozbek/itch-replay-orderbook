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
    itch::Orderbook  book{};

    SECTION("Add BID")
    {
        book.add({ 100, 100, 999900, itch::Side::BID });
        book.add({ 101, 200, 999800, itch::Side::BID });
        book.add({ 102, 25, 999900, itch::Side::BID });

        const auto value{ book.best(itch::Side::BID) };

        REQUIRE(value->first == 999900);
        REQUIRE(value->second == 125);
    }

    SECTION("Add ASK")
    {
        book.add({ 103, 80, 1000200, itch::Side::ASK });
        book.add({ 104, 40, 1000100, itch::Side::ASK });

        const auto value{ book.best(itch::Side::ASK) };

        REQUIRE(value->first == 1000100);
        REQUIRE(value->second == 40);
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
        book.add({ 100, 100, 999900, itch::Side::BID });
        book.add({ 101, 200, 999800, itch::Side::BID });
        book.add({ 102, 25, 999900, itch::Side::BID });

        const auto value{ book.best(itch::Side::BID) };

        REQUIRE(value->first == 999900);
        REQUIRE(value->second == 125);
    }

    SECTION("Best ASK")
    {
        book.add({ 103, 80, 1000200, itch::Side::ASK });
        book.add({ 104, 40, 1000100, itch::Side::ASK });

        const auto value{ book.best(itch::Side::ASK) };

        REQUIRE(value->first == 1000100);
        REQUIRE(value->second == 40);
    }

    SECTION("Empty best BID after full execution")
    {
        book.add({ 100, 125, 999900, itch::Side::BID });

        book.execute(100, 70);

        const auto value{ book.best(itch::Side::BID) };

        REQUIRE(value.has_value());
        REQUIRE(value->first == 999900);
        REQUIRE(value->second == 55);

        book.execute(100, 55);

        REQUIRE_FALSE(book.best(itch::Side::BID).has_value());
    }
}

TEST_CASE("Orderbook::execute() should remove orders when filled", "[Orderbook]")
{
    SECTION("Execute BID")
    {
        itch::Orderbook book{};

        book.add({ 100, 100, 999900, itch::Side::BID });
        book.add({ 101, 200, 999800, itch::Side::BID });
        book.add({ 102, 25, 999900, itch::Side::BID });

        book.execute(100, 100);

        const auto value{ book.best(itch::Side::BID) };

        REQUIRE(value->first == 999900);
        REQUIRE(value->second == 25);
    }

    SECTION("Partial execute should lower quantity")
    {
        itch::Orderbook  book{};

        book.add({ 100, 100, 999900, itch::Side::BID });
        book.add({ 101, 200, 999800, itch::Side::BID });
        book.add({ 102, 25, 999900, itch::Side::BID });

        book.execute(100, 50);

        const auto value{ book.best(itch::Side::BID) };

        REQUIRE(value->first == 999900);
        REQUIRE(value->second == 75);
    }
}

TEST_CASE("Orderbook::cancel() reduces resting quantity and removes empty price levels", "[Orderbook]")
{
    itch::Orderbook book{};
    book.add({ 100, 100, 999900, itch::Side::BID });
    book.add({ 101, 40, 999800, itch::Side::BID });

    book.execute(100, 30);
    book.cancel(100, 20);

    const auto partial_bid{ book.best(itch::Side::BID) };
    REQUIRE(partial_bid.has_value());
    CHECK(partial_bid->first == 999900);
    CHECK(partial_bid->second == 50);

    REQUIRE_THROWS_AS(book.cancel(100, 51), std::runtime_error);
    book.cancel(100, 50);

    const auto next_bid{ book.best(itch::Side::BID) };
    REQUIRE(next_bid.has_value());
    CHECK(next_bid->first == 999800);
    CHECK(next_bid->second == 40);
    CHECK(book.find(999900).empty());
}

TEST_CASE("Orderbook::remove() deletes the entire remaining order by reference", "[Orderbook]")
{
    itch::Orderbook book{};
    book.add({ 100, 100, 999900, itch::Side::BID });
    book.add({ 101, 40, 999800, itch::Side::BID });
    book.execute(100, 50);

    book.remove(100);

    const auto bid{ book.best(itch::Side::BID) };
    REQUIRE(bid.has_value());
    CHECK(bid->first == 999800);
    CHECK(bid->second == 40);
    CHECK(book.find(999900).empty());
    CHECK_NOTHROW(book.remove(100));
}

TEST_CASE("Orderbook::replace() transfers the order to a new reference", "[Orderbook]")
{
    itch::Orderbook book{};
    book.add({ 101, 100, 999900, itch::Side::BID });

    SECTION("The replacement has the new price and quantity")
    {
        book.replace(101, 102, 40, 1000000);

        const auto replacement{ book.best(itch::Side::BID) };
        REQUIRE(replacement.has_value());
        CHECK(replacement->first == 1000000);
        CHECK(replacement->second == 40);
        CHECK(book.find(999900).empty());

        book.execute(101, 10);
        book.execute(102, 10);

        const auto bid{ book.best(itch::Side::BID) };
        REQUIRE(bid.has_value());
        CHECK(bid->first == 1000000);
        CHECK(bid->second == 30);
    }

    SECTION("A duplicate replacement reference leaves both orders in the book")
    {
        book.add({ 102, 25, 1000100, itch::Side::ASK });

        REQUIRE_THROWS_AS(book.replace(101, 102, 40, 1000000), std::runtime_error);

        const auto bid{ book.best(itch::Side::BID) };
        const auto ask{ book.best(itch::Side::ASK) };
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
        itch::Order{ 101, 100, 100, itch::Side::BID },
        itch::Order{ 102, 40, 96, itch::Side::BID },
        itch::Order{ 103, 30, 98, itch::Side::BID },
        itch::Order{ 104, 20, 102, itch::Side::BID },
        itch::Order{ 105, 25, 100, itch::Side::BID },
        itch::Order{ 201, 70, 110, itch::Side::ASK },
        itch::Order{ 202, 50, 108, itch::Side::ASK },
        itch::Order{ 203, 40, 112, itch::Side::ASK },
        itch::OrderExecuted{ { 101, 30 } },
        itch::OrderCanceled{ { 202, 10 } },
        itch::OrderDeleted{ 104 },
        itch::OrderReplacement{ 103, 106, 15, 98 },
        itch::OrderReplacement{ 201, 204, 35, 109 },
        itch::OrderExecuted{ { 202, 40 } },
        itch::OrderDeleted{ 106 },
        itch::OrderDeleted{ 102 },
        itch::OrderDeleted{ 105 },
        itch::OrderExecuted{ { 101, 70 } },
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

        for (itch::Price price{ 96 }; price <= 112; ++price) {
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
        itch::Order{ 1, 50, 0, itch::Side::BID },
        itch::Order{ 2, 60, 6300, itch::Side::BID },
        itch::Order{ 3, 70, 6400, itch::Side::BID },
        itch::Order{ 4, 80, 6401, itch::Side::BID },
        itch::Order{ 5, 90, 12900, itch::Side::BID },
        itch::Order{ 6, 40, 12901, itch::Side::ASK },
        itch::Order{ 7, 45, 13000, itch::Side::ASK },
        itch::Order{ 8, 55, 5'000'000, itch::Side::ASK },
        itch::Order{ 9, 65, 5'000'100, itch::Side::ASK },
        itch::OrderDeleted{ 5 },
        itch::OrderDeleted{ 4 },
        itch::OrderReplacement{ 3, 10, 25, 6450 },
        itch::OrderDeleted{ 10 },
        itch::OrderDeleted{ 6 },
        itch::OrderDeleted{ 7 },
        itch::OrderExecuted{ { 8, 55 } },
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

    CHECK((ladder.best(itch::Side::BID) == itch::BestQuote{ { 0, 50 } }));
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
        map.add({ reference, 10, price, itch::Side::BID });
        indexed.add({ reference, 10, price, itch::Side::BID });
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
    original.add({ 1, 10, grid_price, itch::Side::BID });
    original.add({ 2, 20, fallback_price, itch::Side::ASK });
    original.add({ 3, 30, fallback_price, itch::Side::ASK });
    original.remove(3);

    itch::IndexedLadderOrderbook copied{ original };
    itch::IndexedLadderOrderbook assigned;
    assigned = original;
    original.remove(1);
    original.remove(2);

    itch::IndexedLadderOrderbook moved{ std::move(copied) };
    moved.execute(1, 4);
    moved.remove(2);
    CHECK((moved.best(itch::Side::BID) == itch::BestQuote{ { grid_price, 6 } }));
    CHECK_FALSE(moved.best(itch::Side::ASK).has_value());
    CHECK_FALSE(original.best(itch::Side::BID).has_value());

    moved = std::move(assigned);
    moved.cancel(2, 5);
    CHECK((moved.best(itch::Side::BID) == itch::BestQuote{ { grid_price, 10 } }));
    CHECK((moved.best(itch::Side::ASK) == itch::BestQuote{ { fallback_price, 15 } }));
}
