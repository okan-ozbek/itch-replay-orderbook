#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

#include <catch2/catch_test_macros.hpp>

#include "../include/itch_decoder.h"

TEST_CASE("Add Order decoder reads the fields needed by the order book", "[ItchDecoder]")
{
    std::array<std::byte, 36> payload{ std::byte{ 0x41 } };
    constexpr std::size_t order_reference_offset{ 11 };
    constexpr std::array reference{
        std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x01 },
        std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x65 }
    };
    std::ranges::copy(reference, payload.begin() + order_reference_offset);

    constexpr std::size_t shares_offset{ 20 };
    constexpr std::array shares{
        std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x64 }
    };
    std::ranges::copy(shares, payload.begin() + shares_offset);

    constexpr std::size_t side_offset{ 19 };
    payload[side_offset] = std::byte{ 0x42 };

    constexpr std::size_t price_offset{ 32 };
    constexpr std::array price{
        std::byte{ 0x00 }, std::byte{ 0x0F }, std::byte{ 0x41 }, std::byte{ 0xDC }
    };
    std::ranges::copy(price, payload.begin() + price_offset);

    CHECK(decode_add_order_reference(payload) == std::uint64_t{ 0x0000000100000065 });
    CHECK(decode_add_order_shares(payload) == 100);
    CHECK(decode_add_order_side(payload) == Side::BID);
    CHECK(decode_add_order_price(payload) == 999900);

    payload[side_offset] = std::byte{ 0x53 };
    CHECK(decode_add_order_side(payload) == Side::ASK);
}

TEST_CASE("Add Order decoder rejects invalid payloads", "[ItchDecoder]")
{
    SECTION("Truncated message")
    {
        constexpr std::array<std::byte, 35> payload{ std::byte{ 0x41 } };

        CHECK_THROWS_AS(decode_add_order_reference(payload), std::runtime_error);
        CHECK_THROWS_AS(decode_add_order_shares(payload), std::runtime_error);
        CHECK_THROWS_AS(decode_add_order_side(payload), std::runtime_error);
        CHECK_THROWS_AS(decode_add_order_price(payload), std::runtime_error);
    }

    SECTION("Unexpected message type")
    {
        constexpr std::array<std::byte, 36> payload{ std::byte{ 0x46 } };

        CHECK_THROWS_AS(decode_add_order_reference(payload), std::runtime_error);
        CHECK_THROWS_AS(decode_add_order_shares(payload), std::runtime_error);
        CHECK_THROWS_AS(decode_add_order_side(payload), std::runtime_error);
        CHECK_THROWS_AS(decode_add_order_price(payload), std::runtime_error);
    }

    SECTION("Unexpected side code")
    {
        std::array<std::byte, 36> payload{ std::byte{ 0x41 } };
        constexpr std::size_t side_offset{ 19 };
        payload[side_offset] = std::byte{ 0x58 };

        CHECK_THROWS_AS(decode_add_order_side(payload), std::runtime_error);
    }
}
