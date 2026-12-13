//
// Created by Okan Özbek on 11/12/2026.
//

#include <stdexcept>

#include <catch2/catch_test_macros.hpp>

#include "../include/orderbook.h"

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
