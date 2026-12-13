# Nasdaq ITCH replay and order book

A C++23 tool that replays a Nasdaq TotalView-ITCH 5.0 capture, rebuilds one symbol's displayed order book, and reports the best bid and ask at chosen times.

**34.49 million book updates/s** on 1.51 million historical AAPL events, **2.69×** the `std::map` baseline. Double-buffered read-ahead cut a warm-cache replay of the full 8.25 GB capture for AAPL from **1.21 s to 0.67 s**.

## Architecture

![Sequence diagram showing the capture being read in order, filtered by symbol, decoded, and applied to the order book before returning the final best bid and ask.](docs/replay-sequence.svg)

One thread applies updates in feed order using exact integer prices. Replay starts at the beginning so earlier orders are present at later checkpoints. With `--reader read-ahead`, a second thread fills one 4 MiB buffer while replay consumes the other.

## Four ways to store the same book

| Book | Why it exists | Updates/s | Peak book memory |
| --- | --- | ---: | ---: |
| **Map** | Ordered price levels make a straightforward reference book. | 12.81M | 2.55 MiB |
| **Sorted vector** | Tests whether contiguous storage pays off. Adding and removing levels shifts entries. | 6.39M | 2.56 MiB |
| **Price ladder** | Looks up common prices directly and finds occupied levels with a bitmap. A map handles prices outside the grid. | 18.35M | 5.29 MiB |
| **Indexed ladder** | A flat order-ID index finds stable slots in a pool. Slot links preserve order at each price and allow direct removal. | **34.49M** | 4.80 MiB |

Median of five single-threaded Release runs on a Ryzen 9 9950X with GCC 13.1, using predecoded AAPL updates. All four books agreed on the 10:00 and noon quotes. Peak memory covers the book and its live allocations.

## Latency per order update
![Smooth latency distribution for all four books. The horizontal axis is update latency in nanoseconds. The vertical axis is the number of sampled updates in each 20 ns band.](docs/benchmarks/aapl-latency-distribution.svg)

The curves connect measured 20 ns bins up to 400 ns. The bars use the full sample.

![Grouped latency bars for the minimum, p50, p95, p99, and maximum. The indexed ladder measured 50 ns at p50 and 100 ns at p99.](docs/benchmarks/aapl-latency-quantiles.svg)

Both charts use about 945,000 timings per book. Max is the slowest sample. Timings include a **20 ns median** timer cost, measured separately. [Update counts CSV](docs/benchmarks/aapl-latency-counts.csv) · [Percentiles CSV](docs/benchmarks/aapl-latency.csv)

## Try it

Build with CMake and a C++23 compiler. The fixture prints a bid of 70 shares.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
./build/itch_replay tests/fixtures/multi-symbol.itch ALPHA --book indexed-ladder
```

For multi-config builds, use `build/Release/`. Windows executables end in `.exe`.

For a real session, extract [Nasdaq's Dec. 30 capture](https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/12302019.NASDAQ_ITCH50.gz) into `data/itch/`. Checkpoint times use Eastern Time.

```sh
./build/itch_replay data/itch/12302019.NASDAQ_ITCH50 AAPL --book indexed-ladder --at 10:00 --at 12:00
```

[Reproduce the benchmarks](docs/roadmap.md)
