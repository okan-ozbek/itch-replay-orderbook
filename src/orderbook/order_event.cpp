#include <itch/orderbook/order_event.h>

#include <unordered_map>

namespace itch {

std::size_t remap_order_references(const std::span<OrderEvent> events)
{
    std::unordered_map<OrderReference, OrderReference> references;
    const auto remap = [&](OrderReference& reference) {
        reference = references.try_emplace(reference, references.size()).first->second;
    };

    for (auto& event : events) {
        std::visit([&](auto& order_event) {
            if constexpr (
                requires { order_event.id; }
            ) {
                remap(order_event.id);
            }
            else if constexpr (
                requires { order_event.change.reference; }
            ) {
                remap(order_event.change.reference);
            }
            else if constexpr (
                requires { order_event.reference; }
            ) {
                remap(order_event.reference);
            }
            else {
                remap(order_event.old_reference);
                remap(order_event.new_reference);
            }
        }, event);
    }

    return references.size();
}

} // namespace itch
