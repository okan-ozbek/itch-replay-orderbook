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

    book.add({ 100, 999900, 100, Side::BID });
    book.add({ 101, 999800, 200, Side::BID });
    book.add({ 102, 999900, 25, Side::BID });

    book.add({ 103, 1000200, 80, Side::ASK });
    book.add({ 104, 1000100, 40, Side::ASK });

    const auto result{
        std::format(
            "BID: {} @ {} | ASK: {} @ {}",
            book.best(Side::BID).second,
            book.best(Side::BID).first,
            book.best(Side::ASK).second,
            book.best(Side::ASK).first
        )
    };

    std::cout << result << std::endl;

    return 0;
}
