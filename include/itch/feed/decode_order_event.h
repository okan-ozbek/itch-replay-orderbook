#ifndef ITCH_REPLAY_ORDERBOOK_DECODE_ORDER_EVENT_H
#define ITCH_REPLAY_ORDERBOOK_DECODE_ORDER_EVENT_H

#include <itch/feed/byte_buffer.h>
#include <itch/orderbook/order_event.h>

namespace itch {

OrderEvent decode_order_event(const ByteBuffer payload);

} // namespace itch

#endif // ITCH_REPLAY_ORDERBOOK_DECODE_ORDER_EVENT_H
