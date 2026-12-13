#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

#include <catch2/catch_test_macros.hpp>

#include "../include/itch_decoder.h"

TEST_CASE("decode_add_order_reference reads all eight bytes in big-endian order", "[ItchDecoder]")
{
    std::array<std::byte, 36> payload{ std::byte{ 0x41 } };
    constexpr std::size_t order_reference_offset{ 11 };
    constexpr std::array reference{
        std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x01 },
        std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x65 }
    };
    std::ranges::copy(reference, payload.begin() + order_reference_offset);

    REQUIRE(decode_add_order_reference(payload) == std::uint64_t{ 0x0000000100000065 });
}

TEST_CASE("decode_add_order_reference rejects invalid Add Order payloads", "[ItchDecoder]")
{
    SECTION("Truncated message")
    {
        constexpr std::array<std::byte, 35> payload{ std::byte{ 0x41 } };

        REQUIRE_THROWS_AS(decode_add_order_reference(payload), std::runtime_error);
    }

    SECTION("Unexpected message type")
    {
        constexpr std::array<std::byte, 36> payload{ std::byte{ 0x46 } };

        REQUIRE_THROWS_AS(decode_add_order_reference(payload), std::runtime_error);
    }
}
