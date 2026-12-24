#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include <itch/feed/itch_decoder.h>
#include <itch/orderbook/apply_order_event.h>
#include <itch/orderbook/orderbook.h>
#include <itch/replay/replay.h>

namespace {

constexpr std::array order_reference_bytes{
    std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x01 },
    std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x00 }, std::byte{ 0x65 }
};

constexpr auto make_add_order_payload()
{
    std::array<std::byte, 36> payload{ std::byte{ 'A' } };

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
    std::array<std::byte, 31> payload{ std::byte{ 'E' } };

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
    std::array<std::byte, 35> payload{ std::byte{ 'U' } };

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

constexpr auto make_attributed_add_order_payload()
{
    constexpr std::array attribution{
        std::byte{ 'T' }, std::byte{ 'E' }, std::byte{ 'S' }, std::byte{ 'T' }
    };

    auto add_order{ make_add_order_payload() };

    add_order.front() = std::byte{ 'F' };

    std::array<std::byte, add_order.size() + attribution.size()> payload{};

    const auto after_order{ std::ranges::copy(add_order, payload.begin()).out };

    std::ranges::copy(attribution, after_order);

    return payload;
}

constexpr auto make_priced_execution_payload()
{
    constexpr auto execution{ make_execute_order_payload() };
    constexpr std::size_t printable_offset{ 31 };
    constexpr std::size_t price_offset{ 32 };
    constexpr std::array execution_price{
        std::byte{ 0x00 }, std::byte{ 0x0F }, std::byte{ 0x42 }, std::byte{ 0x40 }
    };

    std::array<std::byte, 36> payload{};
    std::ranges::copy(execution, payload.begin());

    payload.front() = std::byte{ 'C' };
    payload[printable_offset] = std::byte{ 'N' };

    std::ranges::copy(execution_price, payload.begin() + price_offset);

    return payload;
}

constexpr void set_stock_locate(const std::span<std::byte> payload, const itch::StockLocate locate)
{
    constexpr std::size_t locate_offset{ 1 };
    constexpr unsigned int byte_radix{ 256 };

    const auto locate_bytes{ payload.subspan(locate_offset, sizeof(itch::StockLocate)) };

    locate_bytes.front() = static_cast<std::byte>(locate / byte_radix);
    locate_bytes.back() = static_cast<std::byte>(locate % byte_radix);
}

void set_timestamp(const std::span<std::byte> payload, const itch::ItchTimestamp time)
{
    auto encoded{ static_cast<std::uint64_t>(time.count()) };
    auto timestamp_bytes{ payload.subspan(5, 6) };
    for (auto byte{ timestamp_bytes.rbegin() }; byte != timestamp_bytes.rend(); ++byte) {
        *byte = static_cast<std::byte>(encoded & 0xFF);
        encoded >>= 8;
    }
}

constexpr auto make_stock_directory_payload(const itch::StockLocate locate, const std::string_view symbol)
{
    std::array<std::byte, 39> payload{ std::byte{ 'R' } };

    set_stock_locate(payload, locate);

    constexpr std::size_t symbol_offset{ 11 };
    constexpr std::size_t symbol_size{ 8 };
    const auto symbol_bytes{ std::span{ payload }.subspan(symbol_offset, symbol_size) };

    std::ranges::fill(symbol_bytes, std::byte{ 0x20 });
    std::ranges::transform(symbol, symbol_bytes.begin(), [](const char character) {
        return static_cast<std::byte>(character);
    });

    return payload;
}

void append_frame(std::vector<std::byte>& frames, const itch::ByteBuffer payload)
{
    constexpr std::size_t byte_radix{ 256 };

    frames.push_back(static_cast<std::byte>(payload.size() / byte_radix));
    frames.push_back(static_cast<std::byte>(payload.size() % byte_radix));
    frames.insert(frames.end(), payload.begin(), payload.end());
}

std::istringstream frame_stream(const itch::ByteBuffer frames)
{
    return std::istringstream{ std::string{ reinterpret_cast<const char*>(frames.data()), frames.size() } };
}

} // namespace

TEST_CASE("Add Order decoder reads the fields needed by the order book", "[ItchDecoder]")
{
    auto payload{ make_add_order_payload() };
    const auto [reference, shares, price, side]{ itch::decode_add_order(payload) };

    CHECK(reference == itch::OrderReference{ 0x0000000100000065 });
    CHECK(shares == itch::Quantity{ 100 });
    CHECK(side == itch::Side::BID);
    CHECK(price == itch::Price{ 999900 });

    constexpr std::size_t side_offset{ 19 };
    payload[side_offset] = std::byte{ 'S' };

    CHECK(itch::decode_add_order(payload).side == itch::Side::ASK);
}

TEST_CASE("Order Executed decoder reads the order reference and executed shares", "[ItchDecoder]")
{
    constexpr auto payload{ make_execute_order_payload() };
    const auto [reference, shares]{ itch::decode_execute_order(payload) };

    CHECK(reference == itch::OrderReference{ 0x0000000100000065 });
    CHECK(shares == itch::Quantity{ 30 });
}

TEST_CASE("A framed Add Order followed by Order Executed reduces the best bid", "[Replay]")
{
    constexpr auto frames{ make_add_execute_frames() };

    itch::Orderbook book{};
    itch::replay(frames, book);

    const auto bid{ book.best(itch::Side::BID) };

    REQUIRE(bid.has_value());
    CHECK(bid->price == itch::Price{ 999900 });
    CHECK(bid->quantity == 70);
    CHECK_FALSE(book.best(itch::Side::ASK).has_value());
}

TEST_CASE("A framed Order Cancel reduces the best bid after an execution", "[Replay]")
{
    constexpr auto add_execute_frames{ make_add_execute_frames() };
    constexpr std::array cancel_prefix{ std::byte{ 0x00 }, std::byte{ 0x17 } };

    std::array<std::byte, 23> cancel_order{ std::byte{ 'X' } };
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

    itch::Orderbook book{};
    itch::replay(frames, book);

    const auto bid{ book.best(itch::Side::BID) };

    REQUIRE(bid.has_value());
    CHECK(bid->price == itch::Price{ 999900 });
    CHECK(bid->quantity == 50);
    CHECK_FALSE(book.best(itch::Side::ASK).has_value());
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

    itch::Orderbook book{};
    itch::replay(frames, book);

    const auto bid{ book.best(itch::Side::BID) };

    REQUIRE(bid.has_value());
    CHECK(bid->price == itch::Price{ 999800 });
    CHECK(bid->quantity == 40);
    CHECK(book.find(itch::Price{ 999900 }).empty());
}

TEST_CASE("Order Replace decoder reads both references, shares, and price", "[ItchDecoder]")
{
    auto payload{ make_replace_order_payload() };

    SECTION("Valid payload")
    {
        const auto [old_reference, new_reference, shares, price]{ itch::decode_replace_order(payload) };
        CHECK(old_reference == itch::OrderReference{ 0x0000000100000065 });
        CHECK(new_reference == itch::OrderReference{ 0x0000000200000066 });
        CHECK(shares == itch::Quantity{ 40 });
        CHECK(price == itch::Price{ 1000000 });
    }

    SECTION("Truncated payload")
    {
        const auto truncated{ itch::ByteBuffer{ payload }.first(payload.size() - 1) };
        CHECK_THROWS_AS(itch::decode_replace_order(truncated), std::runtime_error);
    }

    SECTION("Unexpected message type")
    {
        payload.front() = std::byte{ 0x45 };
        CHECK_THROWS_AS(itch::decode_replace_order(payload), std::runtime_error);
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

    const std::array<itch::ByteBuffer, 6> chunks{
        add_prefix, add_order, replace_prefix, replace_order, execute_prefix, execute_order
    };
    auto write_position{ frames.begin() };
    for (const auto chunk : chunks) {
        write_position = std::ranges::copy(chunk, write_position).out;
    }

    itch::Orderbook book{};
    itch::replay(frames, book);

    const auto bid{ book.best(itch::Side::BID) };

    REQUIRE(bid.has_value());
    CHECK(bid->price == itch::Price{ 1000000 });
    CHECK(bid->quantity == 30);
    CHECK(book.find(itch::Price{ 999900 }).empty());
    CHECK_FALSE(book.best(itch::Side::ASK).has_value());
}

TEST_CASE("Replay applies a priced execution at the resting price", "[Replay]")
{
    constexpr auto add_order{ make_add_order_payload() };
    constexpr auto priced_execution{ make_priced_execution_payload() };

    const auto [reference, shares, execution_price]{ itch::decode_execute_order_with_price(priced_execution) };
    CHECK(reference == itch::OrderReference{ 0x0000000100000065 });
    CHECK(shares == itch::Quantity{ 30 });
    CHECK(execution_price == itch::Price{ 1000000 });

    std::vector<std::byte> frames;
    append_frame(frames, add_order);
    append_frame(frames, priced_execution);

    itch::Orderbook book{};
    itch::replay(frames, book);

    const auto bid{ book.best(itch::Side::BID) };
    REQUIRE(bid.has_value());
    CHECK(bid->price == itch::Price{ 999900 });
    CHECK(bid->quantity == 70);
    CHECK(book.find(itch::Price{ 1000000 }).empty());
}

TEST_CASE("Replay routes attributed adds and executions to their stock locate", "[Replay]")
{
    constexpr itch::StockLocate alpha_locate{ 0x0102 };
    constexpr itch::StockLocate beta_locate{ 0x0201 };
    constexpr auto alpha_directory{ make_stock_directory_payload(alpha_locate, "ALPHA") };
    constexpr auto beta_directory{ make_stock_directory_payload(beta_locate, "BETA") };

    std::array<std::byte, 12> system_event{ std::byte{ 0x53 } };
    system_event.back() = std::byte{ 0x4F };

    auto alpha_order{ make_add_order_payload() };
    set_stock_locate(alpha_order, alpha_locate);

    auto beta_order{ make_attributed_add_order_payload() };
    set_stock_locate(beta_order, beta_locate);

    constexpr std::size_t reference_offset{ 11 };
    std::ranges::copy(replacement_reference_bytes, beta_order.begin() + reference_offset);

    constexpr std::size_t side_offset{ 19 };
    beta_order[side_offset] = std::byte{ 0x53 };

    auto priced_execution{ make_priced_execution_payload() };
    set_stock_locate(priced_execution, alpha_locate);

    std::vector<std::byte> frames;
    append_frame(frames, system_event);
    append_frame(frames, alpha_directory);
    append_frame(frames, beta_directory);
    append_frame(frames, alpha_order);
    append_frame(frames, beta_order);
    append_frame(frames, priced_execution);

    itch::SymbolOrderbooks books{};
    itch::replay(frames, books);

    REQUIRE(books.size() == 2);
    auto&[alpha_symbol, alpha_book]{ books.at(alpha_locate) };
    auto&[beta_symbol, beta_book]{ books.at(beta_locate) };
    CHECK(alpha_symbol == "ALPHA");
    CHECK(beta_symbol == "BETA");

    const auto alpha_bid{ alpha_book.best(itch::Side::BID) };
    const auto beta_ask{ beta_book.best(itch::Side::ASK) };

    REQUIRE(alpha_bid.has_value());
    REQUIRE(beta_ask.has_value());
    CHECK(alpha_bid->price == itch::Price{ 999900 });
    CHECK(alpha_bid->quantity == 70);
    CHECK(beta_ask->price == itch::Price{ 999900 });
    CHECK(beta_ask->quantity == 100);
    CHECK_FALSE(alpha_book.best(itch::Side::ASK).has_value());
    CHECK_FALSE(beta_book.best(itch::Side::BID).has_value());
}

TEST_CASE("Symbol replay rejects an order without a directory entry", "[Replay]")
{
    auto add_order{ make_add_order_payload() };

    set_stock_locate(add_order, itch::StockLocate{ 0x0102 });

    std::vector<std::byte> frames;
    append_frame(frames, add_order);

    itch::SymbolOrderbooks books{};

    REQUIRE_THROWS_AS(itch::replay(frames, books), std::runtime_error);
    CHECK(books.empty());
}

TEST_CASE("Streaming replay applies only the selected symbol's displayed order updates", "[Replay]")
{
    constexpr itch::StockLocate alpha_locate{ 1 };
    constexpr itch::StockLocate beta_locate{ 2 };
    constexpr auto alpha_directory{ make_stock_directory_payload(alpha_locate, "ALPHA") };
    constexpr auto beta_directory{ make_stock_directory_payload(beta_locate, "BETA") };
    constexpr std::array<std::byte, 35> decline_levels{ std::byte{ 'V' } };

    auto alpha_order{ make_add_order_payload() };
    set_stock_locate(alpha_order, alpha_locate);
    auto beta_order{ make_add_order_payload() };
    set_stock_locate(beta_order, beta_locate);

    auto alpha_execution{ make_execute_order_payload() };
    set_stock_locate(alpha_execution, alpha_locate);
    auto beta_execution{ make_execute_order_payload() };
    set_stock_locate(beta_execution, beta_locate);
    constexpr std::size_t executed_shares_low_byte{ 22 };
    beta_execution[executed_shares_low_byte] = std::byte{ 101 }; // Would overfill BETA's 100 shares.

    std::array<std::byte, 44> non_cross_trade{ std::byte{ 'P' } };
    set_stock_locate(non_cross_trade, alpha_locate);

    std::vector<std::byte> frames;
    append_frame(frames, decline_levels);
    append_frame(frames, alpha_directory);
    append_frame(frames, beta_directory);
    append_frame(frames, alpha_order);
    append_frame(frames, beta_order);
    append_frame(frames, non_cross_trade);
    append_frame(frames, beta_execution);
    append_frame(frames, alpha_execution);

    auto input{ frame_stream(frames) };
    auto book{ itch::replay_symbol(input, "ALPHA") };
    const auto bid{ book.best(itch::Side::BID) };
    
    REQUIRE(bid.has_value());
    CHECK(bid->price == itch::Price{ 999900 });
    CHECK(bid->quantity == 70);
    CHECK_FALSE(book.best(itch::Side::ASK).has_value());

    auto workload_input{ frame_stream(frames) };
    const auto events{ itch::load_symbol_order_events(workload_input, "ALPHA") };

    REQUIRE(events.size() == 2);

    itch::Orderbook predecoded_book;

    for (const auto& event : events) {
        itch::apply_order_event(event, predecoded_book);
    }

    CHECK(predecoded_book.best(itch::Side::BID) == book.best(itch::Side::BID));
    CHECK(predecoded_book.best(itch::Side::ASK) == book.best(itch::Side::ASK));
}

TEST_CASE("Streaming symbol replay reports invalid input", "[Replay]")
{
    constexpr itch::StockLocate alpha_locate{ 1 };
    constexpr auto alpha_directory{ make_stock_directory_payload(alpha_locate, "ALPHA") };
    std::vector<std::byte> frames;
    append_frame(frames, alpha_directory);

    SECTION("The requested symbol is absent")
    {
        auto input{ frame_stream(frames) };
        CHECK_THROWS_WITH(itch::replay_symbol(input, "BETA"), "Symbol 'BETA' is absent from the Stock Directory");
    }

    SECTION("An unknown message is reported before stock routing")
    {
        constexpr std::array payload{ std::byte{ 'Z' }, std::byte{ 0 }, std::byte{ 2 } };
        append_frame(frames, payload);
        auto input{ frame_stream(frames) };
        CHECK_THROWS_WITH(itch::replay_symbol(input, "ALPHA"), "Unsupported ITCH message type in replay (0x5A)");
    }

    SECTION("An update has no preceding directory entry")
    {
        auto order{ make_add_order_payload() };
        set_stock_locate(order, itch::StockLocate{ 2 });
        append_frame(frames, order);
        auto input{ frame_stream(frames) };
        CHECK_THROWS_WITH(itch::replay_symbol(input, "ALPHA"), "ITCH message has no Stock Directory entry for its stock locate");
    }

    SECTION("A later frame ends partway through its payload")
    {
        append_frame(frames, make_add_order_payload());
        frames.pop_back();
        auto input{ frame_stream(frames) };
        CHECK_THROWS_WITH(itch::replay_symbol(input, "ALPHA"), "Incomplete frame payload");
    }
}

TEST_CASE("Replay counts each update to an unknown order in the selected symbol", "[Replay]")
{
    constexpr itch::StockLocate alpha{ 1 };
    constexpr itch::StockLocate beta{ 2 };
    auto add{ make_add_order_payload() };
    auto execute{ make_execute_order_payload() };
    auto priced_execute{ make_priced_execution_payload() };
    auto replace{ make_replace_order_payload() };
    std::array<std::byte, 23> cancel{ std::byte{ 'X' } };
    std::array<std::byte, 19> remove{ std::byte{ 'D' } };
    constexpr std::size_t reference_offset{ 11 };
    std::ranges::copy(order_reference_bytes, cancel.begin() + reference_offset);
    std::ranges::copy(order_reference_bytes, remove.begin() + reference_offset);
    cancel.back() = std::byte{ 10 };
    set_stock_locate(add, alpha);
    set_stock_locate(execute, alpha);
    set_stock_locate(priced_execute, alpha);
    set_stock_locate(replace, alpha);
    set_stock_locate(cancel, alpha);
    set_stock_locate(remove, alpha);
    auto beta_execute{ execute };
    set_stock_locate(beta_execute, beta);

    std::vector<std::byte> frames;
    append_frame(frames, make_stock_directory_payload(alpha, "ALPHA"));
    append_frame(frames, make_stock_directory_payload(beta, "BETA"));
    for (const itch::ByteBuffer payload : std::array<itch::ByteBuffer, 6>{
        execute, priced_execute, cancel, remove, replace, beta_execute
    }) {
        append_frame(frames, payload);
    }
    append_frame(frames, add);
    append_frame(frames, execute);

    const auto check_result = [](const auto& result, const itch::ReplayDiagnostics& diagnostics) {
        CHECK(diagnostics.unknown_order_references == 5);
        CHECK((result.book.best(itch::Side::BID) == itch::Quote{ itch::Price{ 999900 }, 70 }));
    };
    const auto check_streaming = [&](auto book) {
        itch::ReplayDiagnostics diagnostics;
        auto input{ frame_stream(frames) };
        const auto result{
            itch::replay_symbol(input, "ALPHA", {}, itch::FrameReader::PER_FRAME, std::move(book), &diagnostics)
        };
        check_result(result, diagnostics);
    };
    check_streaming(itch::Orderbook{});
    check_streaming(itch::IndexedLadderOrderbook{});

    itch::ReplayDiagnostics diagnostics;
    auto input{ frame_stream(frames) };
    const auto dense{ itch::replay_dense_symbol(input, "ALPHA", {}, itch::FrameReader::PER_FRAME, {}, &diagnostics) };
    check_result(dense, diagnostics);

    itch::SymbolOrderbooks books;
    itch::replay(frames, books, &diagnostics);
    CHECK(diagnostics.unknown_order_references == 6);
}

TEST_CASE("Replay reports both session-end signals and accepts EOF between frames", "[Replay]")
{
    constexpr itch::StockLocate locate{ 1 };
    auto order{ make_add_order_payload() };
    set_stock_locate(order, locate);

    for (const bool session_marker : { false, true }) {
        for (const bool itch_end : { false, true }) {
            CAPTURE(session_marker, itch_end);
            std::vector<std::byte> frames;
            append_frame(frames, make_stock_directory_payload(locate, "ALPHA"));
            append_frame(frames, order);

            std::array<std::byte, 12> system_event{ std::byte{ 'S' } };
            system_event.back() = itch_end ? std::byte{ 'C' } : std::byte{ 'E' };
            append_frame(frames, system_event);
            if (session_marker) {
                frames.insert(frames.end(), { std::byte{}, std::byte{} });
            }

            for (const auto reader : { itch::FrameReader::PER_FRAME, itch::FrameReader::BLOCK, itch::FrameReader::READ_AHEAD }) {
                CAPTURE(reader);
                auto input{ frame_stream(frames) };
                itch::ReplayDiagnostics diagnostics;
                const auto result{ itch::replay_symbol(input, "ALPHA", {}, reader, itch::Orderbook{}, &diagnostics) };
                CHECK(diagnostics.unknown_order_references == 0);
                CHECK(diagnostics.session_end_marker_seen == session_marker);
                CHECK(diagnostics.itch_end_of_messages_seen == itch_end);
                CHECK((result.book.best(itch::Side::BID) == itch::Quote{ itch::Price{ 999900 }, 100 }));

                auto dense_input{ frame_stream(frames) };
                const auto dense{ itch::replay_dense_symbol(dense_input, "ALPHA", {}, reader, {}, &diagnostics) };
                CHECK(diagnostics.unknown_order_references == 0);
                CHECK(diagnostics.session_end_marker_seen == session_marker);
                CHECK(diagnostics.itch_end_of_messages_seen == itch_end);
                CHECK(dense.book.best(itch::Side::BID) == result.book.best(itch::Side::BID));
            }
        }
    }
}

TEST_CASE("Streaming checkpoints include all updates at the requested time", "[Replay]")
{
    using namespace std::chrono_literals;
    constexpr itch::StockLocate locate{ 1 };
    auto directory{ make_stock_directory_payload(locate, "ALPHA") };
    set_timestamp(directory, 9h);

    auto bid{ make_add_order_payload() };
    set_stock_locate(bid, locate);
    set_timestamp(bid, 9h + 30min);

    auto execution{ make_execute_order_payload() };
    set_stock_locate(execution, locate);
    set_timestamp(execution, 10h);

    auto ask{ bid };
    constexpr std::size_t reference_offset{ 11 };
    constexpr std::size_t side_offset{ 19 };
    constexpr std::size_t price_offset{ 32 };
    constexpr std::array ask_price{ std::byte{ 0 }, std::byte{ 0x0F }, std::byte{ 0x42 }, std::byte{ 0x40 } };
    std::ranges::copy(replacement_reference_bytes, ask.begin() + reference_offset);
    ask[side_offset] = std::byte{ 'S' };
    std::ranges::copy(ask_price, ask.begin() + price_offset);
    set_timestamp(ask, 10h);

    auto later_execution{ execution };
    set_timestamp(later_execution, 11h);

    std::array<std::byte, 12> end{ std::byte{ 'S' } };
    end.back() = std::byte{ 'C' };
    set_timestamp(end, 12h);

    std::vector<std::byte> frames;
    append_frame(frames, directory);
    append_frame(frames, bid);
    append_frame(frames, execution);
    append_frame(frames, ask);
    append_frame(frames, later_execution);
    append_frame(frames, end);

    SECTION("Snapshots are chronological and preserve the state at each cutoff")
    {
        const std::vector<itch::ItchTimestamp> times{ 12h, 10h, 9h, 10h - 1ns, 10h, 11h };
        auto input{ frame_stream(frames) };
        itch::ReplayDiagnostics diagnostics;
        const auto [book, checkpoints]{
            itch::replay_symbol(input, "ALPHA", times, itch::FrameReader::PER_FRAME, itch::Orderbook{}, &diagnostics)
        };
        CHECK(diagnostics.unknown_order_references == 0);
        CHECK(diagnostics.itch_end_of_messages_seen);
        CHECK_FALSE(diagnostics.session_end_marker_seen);
        auto dense_input{ frame_stream(frames) };
        const auto [dense_book, dense_checkpoints]{
            itch::replay_dense_symbol(dense_input, "ALPHA", times, itch::FrameReader::PER_FRAME, {}, &diagnostics)
        };
        CHECK(diagnostics.unknown_order_references == 0);
        CHECK(diagnostics.itch_end_of_messages_seen);
        CHECK_FALSE(diagnostics.session_end_marker_seen);

        REQUIRE(checkpoints.size() == 5);
        CHECK(checkpoints[0].time == 9h);
        CHECK_FALSE(checkpoints[0].bid.has_value());
        CHECK_FALSE(checkpoints[0].ask.has_value());
        CHECK(checkpoints[1].time == 10h - 1ns);
        CHECK((checkpoints[1].bid == itch::Quote{ itch::Price{ 999900 }, 100 }));
        CHECK_FALSE(checkpoints[1].ask.has_value());
        CHECK(checkpoints[2].time == 10h);
        CHECK((checkpoints[2].bid == itch::Quote{ itch::Price{ 999900 }, 70 }));
        CHECK((checkpoints[2].ask == itch::Quote{ itch::Price{ 1000000 }, 100 }));
        CHECK(checkpoints[3].time == 11h);
        CHECK((checkpoints[3].bid == itch::Quote{ itch::Price{ 999900 }, 40 }));
        CHECK(checkpoints[4].time == 12h);
        CHECK(checkpoints[4].bid == book.best(itch::Side::BID));
        CHECK(checkpoints[4].ask == book.best(itch::Side::ASK));
        REQUIRE(dense_checkpoints.size() == checkpoints.size());
        for (std::size_t index{}; index < checkpoints.size(); ++index) {
            CAPTURE(index);
            CHECK(dense_checkpoints[index].time == checkpoints[index].time);
            CHECK(dense_checkpoints[index].bid == checkpoints[index].bid);
            CHECK(dense_checkpoints[index].ask == checkpoints[index].ask);
        }
        CHECK(dense_book.best(itch::Side::BID) == book.best(itch::Side::BID));
        CHECK(dense_book.best(itch::Side::ASK) == book.best(itch::Side::ASK));
    }

    SECTION("The capture does not cover the requested time")
    {
        auto input{ frame_stream(frames) };
        CHECK_THROWS_WITH(itch::replay_symbol(input, "ALPHA", { 12h + 1ns }), "A checkpoint is later than the final ITCH timestamp");
    }

    SECTION("An out-of-order timestamp invalidates the snapshots")
    {
        append_frame(frames, later_execution);
        auto input{ frame_stream(frames) };
        CHECK_THROWS_WITH(itch::replay_symbol(input, "ALPHA", { 10h }), "ITCH timestamps must be in order for checkpoint replay");
    }
}

TEST_CASE("Replay stops at a zero-length frame", "[Replay]")
{
    constexpr std::array end_marker{ std::byte{ 0x00 }, std::byte{ 0x00 } };
    itch::Orderbook book{};
    book.remove(1);
    itch::ReplayDiagnostics diagnostics;

    REQUIRE_NOTHROW(itch::replay(end_marker, book, &diagnostics));
    CHECK(diagnostics.unknown_order_references == 0);
    CHECK(diagnostics.session_end_marker_seen);
    CHECK_FALSE(diagnostics.itch_end_of_messages_seen);
    CHECK_FALSE(book.best(itch::Side::BID).has_value());
    CHECK_FALSE(book.best(itch::Side::ASK).has_value());
}

TEST_CASE("Replay rejects an unsupported ITCH message type", "[Replay]")
{
    constexpr std::array frame{ std::byte{ 0x00 }, std::byte{ 0x01 }, std::byte{ 0x5A } };
    itch::Orderbook book{};

    REQUIRE_THROWS_AS(itch::replay(frame, book), std::runtime_error);
}

TEST_CASE("Add Order decoder rejects invalid payloads", "[ItchDecoder]")
{
    SECTION("Truncated message")
    {
        constexpr std::array<std::byte, 35> payload{ std::byte{ 0x41 } };

        CHECK_THROWS_AS(itch::decode_add_order(payload), std::runtime_error);
    }

    SECTION("Unexpected message type")
    {
        constexpr std::array<std::byte, 36> payload{ std::byte{ 0x43 } };

        CHECK_THROWS_AS(itch::decode_add_order(payload), std::runtime_error);
    }

    SECTION("Unexpected side code")
    {
        std::array<std::byte, 36> payload{ std::byte{ 0x41 } };
        constexpr std::size_t side_offset{ 19 };
        payload[side_offset] = std::byte{ 0x58 };

        CHECK_THROWS_AS(itch::decode_add_order(payload), std::runtime_error);
    }
}
