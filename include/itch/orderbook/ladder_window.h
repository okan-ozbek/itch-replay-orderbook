#ifndef ITCH_REPLAY_ORDERBOOK_LADDER_WINDOW_H
#define ITCH_REPLAY_ORDERBOOK_LADDER_WINDOW_H

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string_view>

#include <itch/orderbook/types.h>

namespace itch {

class LadderWindow
{
public:
    static constexpr std::uint32_t tick_units{ 100 };
    static constexpr std::uint32_t width_units{ 5'000'000 };
    static constexpr std::size_t slot_count{ width_units / tick_units + 1 };

    constexpr LadderWindow() noexcept = default;

    explicit constexpr LadderWindow(const Price base)
        : m_base{ base }
    {
        if (base.units % tick_units != 0 || base.units > std::numeric_limits<std::uint32_t>::max() - width_units) {
            throw std::invalid_argument{ "The ladder base must be cent-aligned and leave room for a $500 window" };
        }
    }

    [[nodiscard]] constexpr Price min_price() const noexcept { return m_base; }
    [[nodiscard]] constexpr Price max_price() const noexcept { return Price{ m_base.units + width_units }; }

    [[nodiscard]] constexpr std::optional<std::size_t> slot_for(const Price price) const noexcept
    {
        // A price below the base wraps past the width of the validated window.
        const auto offset{ static_cast<std::uint32_t>(price.units - m_base.units) };
        if (offset > width_units || offset % tick_units != 0) {
            return std::nullopt;
        }

        return offset / tick_units;
    }

private:
    Price m_base{};
};

inline LadderWindow parse_ladder_base_cents(const std::string_view value)
{
    if (!value.empty()) {
        std::uint32_t cents{};
        const auto end{ value.data() + value.size() };
        const auto [parsed, error]{ std::from_chars(value.data(), end, cents) };
        if (error == std::errc{} && parsed == end && cents <= std::numeric_limits<std::uint32_t>::max() / LadderWindow::tick_units) {
            return LadderWindow{ Price{ cents * LadderWindow::tick_units } };
        }
    }

    throw std::invalid_argument{ "--ladder-base-cents requires a nonnegative price in whole cents" };
}

} // namespace itch

#endif // ITCH_REPLAY_ORDERBOOK_LADDER_WINDOW_H
