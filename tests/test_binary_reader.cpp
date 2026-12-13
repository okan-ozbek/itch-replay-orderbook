#include <array>
#include <cstddef>
#include <stdexcept>

#include <catch2/catch_test_macros.hpp>

#include "../include/binary_reader.h"
#include "../include/inspect.h"

TEST_CASE("read_frame reads consecutive payloads", "[BinaryReader]")
{
    constexpr std::array bytes{
        std::byte{ 0x00 }, std::byte{ 0x02 }, std::byte{ 0xAA }, std::byte{ 0xBB },
        std::byte{ 0x00 }, std::byte{ 0x01 }, std::byte{ 0xCC }
    };

    std::size_t offset{ 0 };

    const auto first{ read_frame(bytes, offset) };

    REQUIRE(first.size() == 2);
    CHECK(std::to_integer<unsigned int>(first[0]) == 0xAA);
    CHECK(std::to_integer<unsigned int>(first[1]) == 0xBB);
    CHECK(offset == 4);

    const auto second{ read_frame(bytes, offset) };

    REQUIRE(second.size() == 1);
    CHECK(std::to_integer<unsigned int>(second[0]) == 0xCC);
    CHECK(offset == 7);
}

TEST_CASE("read_frame reads the length in big-endian order", "[BinaryReader]")
{
    constexpr std::array<std::byte, 2 + 256> bytes{ std::byte{ 0x01 }, std::byte{ 0x00 } };
    std::size_t offset{ 0 };

    const auto payload{ read_frame(bytes, offset) };

    CHECK(payload.size() == 256);
    CHECK(offset == bytes.size());
}

TEST_CASE("read_frame leaves the offset unchanged on truncated input", "[BinaryReader]")
{
    std::size_t offset{ 1 };

    SECTION("Incomplete length")
    {
        constexpr std::array bytes{ std::byte{ 0x00 }, std::byte{ 0x00 } };

        REQUIRE_THROWS_AS(read_frame(bytes, offset), std::runtime_error);
        CHECK(offset == 1);
    }

    SECTION("Incomplete payload")
    {
        constexpr std::array bytes{
            std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x02 }, std::byte{ 0xAA }
        };

        REQUIRE_THROWS_AS(read_frame(bytes, offset), std::runtime_error);
        CHECK(offset == 1);
    }
}

TEST_CASE("inspect counts unknown types and stops at the end marker", "[Inspect]")
{
    constexpr std::array bytes{
        std::byte{ 0x00 }, std::byte{ 0x02 }, std::byte{ 0x41 }, std::byte{ 0x43 },
        std::byte{ 0x00 }, std::byte{ 0x01 }, std::byte{ 0xFF },
        std::byte{ 0x00 }, std::byte{ 0x01 }, std::byte{ 0x41 },
        std::byte{ 0x00 }, std::byte{ 0x00 },
        std::byte{ 0x00 }, std::byte{ 0x01 }, std::byte{ 0x45 }
    };

    const auto counts{ inspect(bytes) };
    CHECK(counts[0x41] == 2);
    CHECK(counts[0xFF] == 1);
    CHECK(counts[0x43] == 0);
    CHECK(counts[0x45] == 0);
    CHECK(counts[0x00] == 0);
}
