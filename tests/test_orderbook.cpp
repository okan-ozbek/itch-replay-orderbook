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
        book.add(999900, 100, Orderbook::Side::BID);
        book.add(999800, 200, Orderbook::Side::BID);
        book.add(999900, 25, Orderbook::Side::BID);

        const auto [price, quantity]{ book.best(Orderbook::Side::BID) };

        REQUIRE(price == 999900);
        REQUIRE(quantity == 125);
    }

    SECTION("Add ASK")
    {
        book.add(1000200, 80, Orderbook::Side::ASK);
        book.add(1000100, 40, Orderbook::Side::ASK);

        const auto [price, quantity]{ book.best(Orderbook::Side::ASK) };

        REQUIRE(price == 1000100);
        REQUIRE(quantity == 40);
    }
}

TEST_CASE("Orderbook::best() should return the best price and quantity for the given side", "[Orderbook]")
{
    Orderbook book{};

    SECTION("Best BID")
    {
        book.add(999900, 100, Orderbook::Side::BID);
        book.add(999800, 200, Orderbook::Side::BID);
        book.add(999900, 25, Orderbook::Side::BID);

        const auto [price, quantity]{ book.best(Orderbook::Side::BID) };

        REQUIRE(price == 999900);
        REQUIRE(quantity == 125);
    }

    SECTION("Best ASK")
    {
        book.add(1000200, 80, Orderbook::Side::ASK);
        book.add(1000100, 40, Orderbook::Side::ASK);

        const auto [price, quantity]{ book.best(Orderbook::Side::ASK) };

        REQUIRE(price == 1000100);
        REQUIRE(quantity == 40);
    }
}