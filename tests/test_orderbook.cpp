//
// Created by Okan Özbek on 11/12/2026.
//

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