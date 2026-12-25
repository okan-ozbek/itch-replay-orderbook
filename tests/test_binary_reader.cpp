#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <ios>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include <itch/feed/binary_reader.h>
#include <itch/replay/inspect.h>

namespace {

constexpr std::array stream_readers{
    itch::FrameReader::PER_FRAME,
    itch::FrameReader::BLOCK,
    itch::FrameReader::READ_AHEAD
};

std::istringstream stream_from(const itch::ByteBuffer bytes)
{
    return std::istringstream{
        std::string{ reinterpret_cast<const char*>(bytes.data()), bytes.size() },
        std::ios::binary
    };
}

} // namespace

TEST_CASE("read_frame reads consecutive payloads", "[BinaryReader]")
{
    constexpr std::array bytes{
        std::byte{ 0x00 }, std::byte{ 0x02 }, std::byte{ 0xAA }, std::byte{ 0xBB },
        std::byte{ 0x00 }, std::byte{ 0x01 }, std::byte{ 0xCC }
    };

    std::size_t offset{ 0 };

    const auto first{ itch::read_frame(bytes, offset) };

    REQUIRE(first.size() == 2);
    CHECK(std::to_integer<unsigned int>(first[0]) == 0xAA);
    CHECK(std::to_integer<unsigned int>(first[1]) == 0xBB);
    CHECK(offset == 4);

    const auto second{ itch::read_frame(bytes, offset) };

    REQUIRE(second.size() == 1);
    CHECK(std::to_integer<unsigned int>(second[0]) == 0xCC);
    CHECK(offset == 7);
}

TEST_CASE("read_frame reads the length in big-endian order", "[BinaryReader]")
{
    constexpr std::array<std::byte, 2 + 256> bytes{ std::byte{ 0x01 }, std::byte{ 0x00 } };
    std::size_t offset{ 0 };

    const auto payload{ itch::read_frame(bytes, offset) };

    CHECK(payload.size() == 256);
    CHECK(offset == bytes.size());
}

TEST_CASE("read_frame leaves the offset unchanged on truncated input", "[BinaryReader]")
{
    std::size_t offset{ 1 };

    SECTION("Incomplete length")
    {
        constexpr std::array bytes{ std::byte{ 0x00 }, std::byte{ 0x00 } };

        REQUIRE_THROWS_AS(itch::read_frame(bytes, offset), std::runtime_error);
        CHECK(offset == 1);
    }

    SECTION("Incomplete payload")
    {
        constexpr std::array bytes{
            std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x02 }, std::byte{ 0xAA }
        };

        REQUIRE_THROWS_AS(itch::read_frame(bytes, offset), std::runtime_error);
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

    const auto counts{ itch::inspect(bytes) };
    CHECK(counts[0x41] == 2);
    CHECK(counts[0xFF] == 1);
    CHECK(counts[0x43] == 0);
    CHECK(counts[0x45] == 0);
    CHECK(counts[0x00] == 0);

    for (const auto reader : stream_readers) {
        CAPTURE(reader);
        auto input{ stream_from(bytes) };
        CHECK(itch::inspect(input, reader) == counts);
    }
}

TEST_CASE("Stream inspection distinguishes clean EOF from incomplete frames", "[Inspect]")
{
    SECTION("Clean EOF after a complete frame")
    {
        constexpr std::array bytes{
            std::byte{ 0x00 }, std::byte{ 0x01 }, std::byte{ 0x41 }
        };
        for (const auto reader : stream_readers) {
            CAPTURE(reader);
            auto input{ stream_from(bytes) };
            input.exceptions(std::ios::failbit | std::ios::badbit);
            CHECK(itch::inspect(input, reader)[0x41] == 1);
        }
    }

    SECTION("EOF in the length prefix")
    {
        constexpr std::array bytes{ std::byte{ 0x00 } };

        for (const auto reader : stream_readers) {
            CAPTURE(reader);
            auto input{ stream_from(bytes) };
            CHECK_THROWS_WITH(itch::inspect(input, reader), "Incomplete frame length");
        }
    }

    SECTION("EOF in the payload")
    {
        constexpr std::array bytes{
            std::byte{ 0x00 }, std::byte{ 0x02 }, std::byte{ 0x41 }
        };
        for (const auto reader : stream_readers) {
            CAPTURE(reader);
            auto input{ stream_from(bytes) };
            CHECK_THROWS_WITH(itch::inspect(input, reader), "Incomplete frame payload");
        }
    }
}

TEST_CASE("Buffered readers preserve messages across block boundaries", "[BinaryReader]")
{
    constexpr std::array bytes{
        std::byte{ 0 }, std::byte{ 1 }, std::byte{ 'A' },
        std::byte{ 0 }, std::byte{ 4 }, std::byte{ 'B' }, std::byte{ 'C' }, std::byte{ 'D' }, std::byte{ 'E' },
        std::byte{ 0 }, std::byte{ 1 }, std::byte{ 'F' },
        std::byte{ 0 }, std::byte{ 0 },
        std::byte{ 0 }, std::byte{ 1 }, std::byte{ 'Z' }
    };
    const std::vector<std::vector<std::byte>> expected{
        { std::byte{ 'A' } },
        { std::byte{ 'B' }, std::byte{ 'C' }, std::byte{ 'D' }, std::byte{ 'E' } },
        { std::byte{ 'F' } }
    };

    for (const std::size_t block_size : { 1u, 2u, 4u, 5u, 7u, 12u }) {
        CAPTURE(block_size);
        for (const bool read_ahead : { false, true }) {
            CAPTURE(read_ahead);
            auto input{ stream_from(bytes) };
            std::vector<std::vector<std::byte>> payloads;

            const auto collect = [&](const itch::ByteBuffer payload) {
                payloads.emplace_back(payload.begin(), payload.end());
            };

            if (read_ahead) {
                itch::detail::for_each_read_ahead_frame(input, collect, block_size);
            }
            else {
                itch::detail::for_each_block_frame(input, collect, block_size);
            }

            CHECK(payloads == expected);
        }
    }
}

TEST_CASE("The block reader accepts the maximum frame across many reads", "[BinaryReader]")
{
    constexpr auto payload_size{ std::numeric_limits<std::uint16_t>::max() };
    constexpr std::size_t block_size{ 17 };
    std::vector<std::byte> bytes(2 + payload_size, std::byte{ 0xAB });
    bytes[0] = std::byte{ 0xFF };
    bytes[1] = std::byte{ 0xFF };

    auto input{ stream_from(bytes) };
    std::size_t count{};
    itch::detail::for_each_block_frame(input, [&](const itch::ByteBuffer payload) {
        ++count;
        CHECK(std::ranges::equal(payload, itch::ByteBuffer{ bytes }.subspan(2)));
    }, block_size);

    CHECK(count == 1);
}

TEST_CASE("Read-ahead stops when the frame visitor throws", "[BinaryReader]")
{
    constexpr std::array bytes{
        std::byte{ 0 }, std::byte{ 1 }, std::byte{ 'A' },
        std::byte{ 0 }, std::byte{ 1 }, std::byte{ 'B' },
        std::byte{ 0 }, std::byte{ 1 }, std::byte{ 'C' },
        std::byte{ 0 }, std::byte{ 1 }, std::byte{ 'D' }
    };
    auto input{ stream_from(bytes) };

    const auto fail = [](itch::ByteBuffer) { throw std::runtime_error{ "Visitor stopped" }; };
    CHECK_THROWS_WITH(itch::detail::for_each_read_ahead_frame(input, fail, 3), "Visitor stopped");
}
