# Replay basics

## What the order book stores

A bid is a resting buy order. An ask is a resting sell order. The best bid is the highest bid price, and the best ask is the lowest ask price. A price level is the total displayed quantity of all resting orders at one price on one side.

We need two ways to look up that state. An order-ID index stores the side, price, and remaining quantity of each order. The price-level book stores aggregate quantities and answers best-price queries. The index matters because an execution or cancel can refer to an existing order ID without repeating its resting price.

## From file bytes to book state

1. **Read a frame.** Nasdaq BinaryFILE puts a two-byte big-endian payload length before each message. The reader uses that length to find the next record and detects truncated input.
2. **Decode an event.** The ITCH decoder reads the message type and its fields. It validates the message length before passing an event to the book. Prices stay as scaled integers in the engine.
3. **Apply the event.** The replay engine processes events in file order. An add creates an order and increases its price level. An execution reduces the order's remaining quantity and updates that same level.

## Walk through the first fixture

Assume a stock-directory record has already mapped the feed's stock identifier to the example symbol.

| Event | Best bid | Best ask |
| --- | --- | --- |
| Add buy order 101 for 100 shares at 99.99 | 100 at 99.99 | Empty |
| Add sell order 102 for 80 shares at 100.01 | 100 at 99.99 | 80 at 100.01 |
| Execute 30 shares of order 101 | 70 at 99.99 | 80 at 100.01 |

The final row is the first test's expected output. It exercises reading a record, decoding an order reference, and finding and updating its price level.

[Nasdaq BinaryFILE specification](https://nasdaqtrader.com/content/technicalSupport/specifications/dataproducts/binaryfile.pdf) · [Nasdaq TotalView-ITCH 5.0 specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHSpecification.pdf)
