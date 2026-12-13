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

        const auto [price, quantity]{ book.best(Side::BID) };

        REQUIRE(price == 999900);
        REQUIRE(quantity == 125);
    }

    SECTION("Add ASK")
    {
        book.add({ 103, 80, 1000200, Side::ASK });
        book.add({ 104, 40, 1000100, Side::ASK });

        const auto [price, quantity]{ book.best(Side::ASK) };

        REQUIRE(price == 1000100);
        REQUIRE(quantity == 40);
    }
}

TEST_CASE("Orderbook::best() should return the best price and quantity for the given side", "[Orderbook]")
{
    Orderbook book{};

    SECTION("Best BID")
    {
        book.add({ 100, 100, 999900, Side::BID });
        book.add({ 101, 200, 999800, Side::BID });
        book.add({ 102, 25, 999900, Side::BID });

        const auto [price, quantity]{ book.best(Side::BID) };

        REQUIRE(price == 999900);
        REQUIRE(quantity == 125);
    }

    SECTION("Best ASK")
    {
        book.add({ 103, 80, 1000200, Side::ASK });
        book.add({ 104, 40, 1000100, Side::ASK });

        const auto [price, quantity]{ book.best(Side::ASK) };

        REQUIRE(price == 1000100);
        REQUIRE(quantity == 40);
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

        const auto [price, quantity]{ book.best(Side::BID) };

        REQUIRE(price == 999900);
        REQUIRE(quantity == 25);
    }
}