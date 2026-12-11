//
// Created by Okan Özbek on 11/12/2026.
//

#include <format>
#include <iostream>
#include <ostream>

#include "../include/orderbook.h"

int main()
{
    Orderbook book{};

    book.add(999900, 100, Orderbook::Side::BID);
    book.add(999800, 200, Orderbook::Side::BID);
    book.add(999900, 25, Orderbook::Side::BID);

    book.add(1000200, 80, Orderbook::Side::ASK);
    book.add(1000100, 40, Orderbook::Side::ASK);

    const auto result{
        std::format(
            "BID: {} @ {} | ASK: {} @ {}",
            book.best(Orderbook::Side::BID).second,
            book.best(Orderbook::Side::BID).first,
            book.best(Orderbook::Side::ASK).second,
            book.best(Orderbook::Side::ASK).first
        )
    };

    std::cout << result << std::endl;

    return 0;
}
