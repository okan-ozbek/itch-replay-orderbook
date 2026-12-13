#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

#include <catch2/catch_test_macros.hpp>

#include "../include/itch_decoder.h"
#include "../include/orderbook.h"
#include "../include/replay.h"

namespace {

constexpr std::array order_reference_bytes{
    std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x01 },
    std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x65 }
};

constexpr auto make_add_order_payload()
{
    std::array<std::byte, 36> payload{ std::byte{ 0x41 } };
    constexpr std::size_t order_reference_offset{ 11 };
    std::ranges::copy(order_reference_bytes, payload.begin() + order_reference_offset);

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

    return payload;
}

constexpr auto make_execute_order_payload()
{
    std::array<std::byte, 31> payload{ std::byte{ 0x45 } };
    constexpr std::size_t order_reference_offset{ 11 };
    std::ranges::copy(order_reference_bytes, payload.begin() + order_reference_offset);

    constexpr std::size_t executed_shares_offset{ 19 };
    constexpr std::array executed_shares{
        std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x1E }
    };
    std::ranges::copy(executed_shares, payload.begin() + executed_shares_offset);

    return payload;
}

constexpr auto make_add_execute_frames()
{
    constexpr auto add_order{ make_add_order_payload() };
    constexpr auto execute_order{ make_execute_order_payload() };
    constexpr std::array add_prefix{ std::byte{ 0x00 }, std::byte{ 0x24 } };
    constexpr std::array execute_prefix{ std::byte{ 0x00 }, std::byte{ 0x1F } };
    constexpr auto add_frame_size{ add_prefix.size() + add_order.size() };
    constexpr auto execute_frame_size{ execute_prefix.size() + execute_order.size() };
    std::array<std::byte, add_frame_size + execute_frame_size> frames{};

    auto write_position{ std::ranges::copy(add_prefix, frames.begin()).out };
    write_position = std::ranges::copy(add_order, write_position).out;
    write_position = std::ranges::copy(execute_prefix, write_position).out;
    std::ranges::copy(execute_order, write_position);

    return frames;
}

constexpr std::array replacement_reference_bytes{
    std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x02 },
    std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x66 }
};

constexpr auto make_replace_order_payload()
{
    std::array<std::byte, 35> payload{ std::byte{ 0x55 } };
    constexpr std::size_t old_reference_offset{ 11 };
    constexpr std::size_t new_reference_offset{ 19 };
    std::ranges::copy(order_reference_bytes, payload.begin() + old_reference_offset);
    std::ranges::copy(replacement_reference_bytes, payload.begin() + new_reference_offset);

    constexpr std::size_t shares_offset{ 27 };
    constexpr std::array shares{
        std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x28 }
    };
    std::ranges::copy(shares, payload.begin() + shares_offset);

    constexpr std::size_t price_offset{ 31 };
    constexpr std::array price{
        std::byte{ 0x00 }, std::byte{ 0x0F }, std::byte{ 0x42 }, std::byte{ 0x40 }
    };
    std::ranges::copy(price, payload.begin() + price_offset);

    return payload;
}

} // namespace

TEST_CASE("Add Order decoder reads the fields needed by the order book", "[ItchDecoder]")
{
    auto payload{ make_add_order_payload() };

    CHECK(decode_add_order_reference(payload) == std::uint64_t{ 0x0000000100000065 });
    CHECK(decode_add_order_shares(payload) == 100);
    CHECK(decode_add_order_side(payload) == Side::BID);
    CHECK(decode_add_order_price(payload) == 999900);

    constexpr std::size_t side_offset{ 19 };
    payload[side_offset] = std::byte{ 0x53 };

    CHECK(decode_add_order_side(payload) == Side::ASK);
}

TEST_CASE("Order Executed decoder reads the order reference and executed shares", "[ItchDecoder]")
{
    constexpr auto payload{ make_execute_order_payload() };

    CHECK(decode_execute_order_reference(payload) == OrderReference{ 0x0000000100000065 });
    CHECK(decode_execute_order_shares(payload) == 30);
}

TEST_CASE("A framed Add Order followed by Order Executed reduces the best bid", "[Replay]")
{
    constexpr auto frames{ make_add_execute_frames() };

    Orderbook book{};
    replay(frames, book);

    const auto bid{ book.best(Side::BID) };
    REQUIRE(bid.has_value());
    CHECK(bid->first == 999900);
    CHECK(bid->second == 70);
    CHECK_FALSE(book.best(Side::ASK).has_value());
}

TEST_CASE("A framed Order Cancel reduces the best bid after an execution", "[Replay]")
{
    constexpr auto add_execute_frames{ make_add_execute_frames() };
    constexpr std::array cancel_prefix{ std::byte{ 0x00 }, std::byte{ 0x17 } };

    std::array<std::byte, 23> cancel_order{ std::byte{ 0x58 } };
    constexpr std::size_t order_reference_offset{ 11 };
    std::ranges::copy(order_reference_bytes, cancel_order.begin() + order_reference_offset);

    constexpr std::size_t canceled_shares_offset{ 19 };
    constexpr std::array canceled_shares{
        std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x14 }
    };
    std::ranges::copy(canceled_shares, cancel_order.begin() + canceled_shares_offset);

    std::array<std::byte, add_execute_frames.size() + cancel_prefix.size() + cancel_order.size()> frames{};
    auto write_position{ std::ranges::copy(add_execute_frames, frames.begin()).out };
    write_position = std::ranges::copy(cancel_prefix, write_position).out;
    std::ranges::copy(cancel_order, write_position);

    Orderbook book{};
    replay(frames, book);

    const auto bid{ book.best(Side::BID) };
    REQUIRE(bid.has_value());
    CHECK(bid->first == 999900);
    CHECK(bid->second == 50);
    CHECK_FALSE(book.best(Side::ASK).has_value());
}

TEST_CASE("A framed Order Delete exposes the next best bid", "[Replay]")
{
    constexpr auto best_order{ make_add_order_payload() };
    auto lower_order{ make_add_order_payload() };
    constexpr std::size_t order_reference_offset{ 11 };
    constexpr std::size_t last_reference_byte{ order_reference_offset + order_reference_bytes.size() - 1 };
    lower_order[last_reference_byte] = std::byte{ 0x66 };

    constexpr std::size_t shares_offset{ 20 };
    constexpr std::array lower_order_shares{
        std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x28 }
    };
    std::ranges::copy(lower_order_shares, lower_order.begin() + shares_offset);

    constexpr std::size_t price_offset{ 32 };
    constexpr std::array lower_order_price{
        std::byte{ 0x00 }, std::byte{ 0x0F }, std::byte{ 0x41 }, std::byte{ 0x78 }
    };
    std::ranges::copy(lower_order_price, lower_order.begin() + price_offset);

    std::array<std::byte, 19> delete_order{ std::byte{ 0x44 } };
    std::ranges::copy(order_reference_bytes, delete_order.begin() + order_reference_offset);

    constexpr std::array add_prefix{ std::byte{ 0x00 }, std::byte{ 0x24 } };
    constexpr std::array delete_prefix{ std::byte{ 0x00 }, std::byte{ 0x13 } };
    constexpr auto add_frame_size{ add_prefix.size() + best_order.size() };
    constexpr auto delete_frame_size{ delete_prefix.size() + delete_order.size() };
    std::array<std::byte, add_frame_size + add_frame_size + delete_frame_size> frames{};

    auto write_position{ std::ranges::copy(add_prefix, frames.begin()).out };
    write_position = std::ranges::copy(best_order, write_position).out;
    write_position = std::ranges::copy(add_prefix, write_position).out;
    write_position = std::ranges::copy(lower_order, write_position).out;
    write_position = std::ranges::copy(delete_prefix, write_position).out;
    std::ranges::copy(delete_order, write_position);

    Orderbook book{};
    replay(frames, book);

    const auto bid{ book.best(Side::BID) };
    REQUIRE(bid.has_value());
    CHECK(bid->first == 999800);
    CHECK(bid->second == 40);
    CHECK(book.find(999900).empty());
}

TEST_CASE("Order Replace decoder reads both references, shares, and price", "[ItchDecoder]")
{
    auto payload{ make_replace_order_payload() };

    SECTION("Valid payload")
    {
        const auto replacement{ decode_replace_order(payload) };
        CHECK(replacement.old_reference == OrderReference{ 0x0000000100000065 });
        CHECK(replacement.new_reference == OrderReference{ 0x0000000200000066 });
        CHECK(replacement.shares == 40);
        CHECK(replacement.price == 1000000);
    }

    SECTION("Truncated payload")
    {
        const auto truncated{ ByteBuffer{ payload }.first(payload.size() - 1) };
        CHECK_THROWS_AS(decode_replace_order(truncated), std::runtime_error);
    }

    SECTION("Unexpected message type")
    {
        payload.front() = std::byte{ 0x45 };
        CHECK_THROWS_AS(decode_replace_order(payload), std::runtime_error);
    }
}

TEST_CASE("Replay applies a fill to the replacement order reference", "[Replay]")
{
    constexpr auto add_order{ make_add_order_payload() };
    constexpr auto replace_order{ make_replace_order_payload() };
    auto execute_order{ make_execute_order_payload() };

    constexpr std::size_t execute_reference_offset{ 11 };
    std::ranges::copy(replacement_reference_bytes, execute_order.begin() + execute_reference_offset);
    constexpr std::size_t executed_shares_offset{ 19 };
    constexpr std::array executed_shares{
        std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x0A }
    };
    std::ranges::copy(executed_shares, execute_order.begin() + executed_shares_offset);

    constexpr std::array add_prefix{ std::byte{ 0x00 }, std::byte{ 0x24 } };
    constexpr std::array replace_prefix{ std::byte{ 0x00 }, std::byte{ 0x23 } };
    constexpr std::array execute_prefix{ std::byte{ 0x00 }, std::byte{ 0x1F } };
    constexpr auto frame_bytes{
        add_prefix.size() + add_order.size() +
        replace_prefix.size() + replace_order.size() +
        execute_prefix.size() + execute_order.size()
    };
    std::array<std::byte, frame_bytes> frames{};

    const std::array<ByteBuffer, 6> chunks{
        add_prefix, add_order, replace_prefix, replace_order, execute_prefix, execute_order
    };
    auto write_position{ frames.begin() };
    for (const auto chunk : chunks) {
        write_position = std::ranges::copy(chunk, write_position).out;
    }

    Orderbook book{};
    replay(frames, book);

    const auto bid{ book.best(Side::BID) };
    REQUIRE(bid.has_value());
    CHECK(bid->first == 1000000);
    CHECK(bid->second == 30);
    CHECK(book.find(999900).empty());
    CHECK_FALSE(book.best(Side::ASK).has_value());
}

TEST_CASE("Replay stops at a zero-length frame", "[Replay]")
{
    constexpr std::array end_marker{ std::byte{ 0x00 }, std::byte{ 0x00 } };
    Orderbook book{};

    REQUIRE_NOTHROW(replay(end_marker, book));
    CHECK_FALSE(book.best(Side::BID).has_value());
    CHECK_FALSE(book.best(Side::ASK).has_value());
}

TEST_CASE("Replay rejects an unsupported ITCH message type", "[Replay]")
{
    constexpr std::array frame{ std::byte{ 0x00 }, std::byte{ 0x01 }, std::byte{ 0x5A } };
    Orderbook book{};

    REQUIRE_THROWS_AS(replay(frame, book), std::runtime_error);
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
