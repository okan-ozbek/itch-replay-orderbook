# Nasdaq ITCH replay and order book

A C++23 tool that replays a Nasdaq TotalView-ITCH 5.0 capture, rebuilds one symbol's displayed order book, and reports the best bid and ask at chosen times.

The streaming indexed ladder replayed AAPL from the 8.25 GB Nasdaq capture in **857 ms** with a warm file cache. In the book-update benchmark, it applied **37.22 million predecoded updates/s** using the original order references.

## Architecture

![Sequence diagram showing the capture being read in order, filtered by symbol, decoded, and applied to the order book before returning the final best bid and ask.](docs/replay-sequence.svg)

One thread applies updates in feed order using exact integer prices. Replay starts at the beginning so earlier orders are present at later checkpoints. With `--reader read-ahead`, a second thread fills one 4 MiB buffer while replay consumes the other.

In the original file-reader benchmark, double-buffered read-ahead cut warm-cache AAPL replay of the 8.25 GB capture from **1.21 s to 0.67 s**.

## AAPL benchmarks

The full-file replay times are medians of five alternating warm-cache runs with `--reader read-ahead`. Streaming applied updates as it read the capture. Dense replay took **970 ms**, **13% longer** than streaming, with event buffering and reference remapping included.

### Offline dense-reference experiment

The dense indexed ladder applied **83.94 million updates/s** to predecoded AAPL events whose order references had already been remapped to array indices. The timed loop measures book updates only. File reads, decoding, reference remapping, and book construction happen outside the timed loop.

With preprocessing complete, the dense book applied updates **2.26× as fast** as the current indexed ladder using original references at 37.22M updates/s and **2.43× as fast** as the previous indexed ladder at 34.49M updates/s.

![Full-file AAPL replay takes 857 ms in streaming mode and 970 ms in dense mode. With predecoded events, the indexed ladder applies 37.22 million updates per second using original references and 83.94 million after dense reference remapping.](docs/benchmarks/aapl-throughput-and-replay.svg)

## Book implementations

| Book | Why it exists | Predecoded updates/s | Peak book memory |
| --- | --- | ---: | ---: |
| **Map** | Ordered price levels make a straightforward reference book. | 13.01M | 2.55 MiB |
| **Sorted vector** | Tests whether contiguous storage pays off. Adding and removing levels shifts entries. | 5.70M | 2.56 MiB |
| **Price ladder** | Looks up common prices directly and finds occupied levels with a bitmap. A map handles prices outside the grid. | 19.90M | 5.29 MiB |
| **Indexed ladder** | A flat index finds original order references. Resting orders cache their price level, and slot links preserve FIFO order. | 37.22M | 4.80 MiB |
| **Indexed ladder with dense references** | Offline preprocessing assigns array indices to order references for direct slot lookup in the same book. | 83.94M | 6.84 MiB |

Median of five single-threaded Release runs on a Ryzen 9 9950X with GCC 13.1. Timed runs use predecoded AAPL updates and exclude reference remapping. Peak memory covers the book and its live allocations.

## Latency per order update
![Latency distribution for all five book configurations, including the dense indexed ladder. Sample counts are grouped in 20 ns bands.](docs/benchmarks/aapl-latency-distribution.svg)

The curves connect measured 20 ns bins up to 400 ns. The bars use the full sample.

![Grouped latency bars for the minimum, p50, p95, p99 and maximum. The dense indexed ladder measured 30 ns at p50 and 50 ns at p99, versus 40 ns and 100 ns with original references.](docs/benchmarks/aapl-latency-quantiles.svg)

Both charts use about 945,000 timings per book. Dense IDs are prepared before timing. Max is the slowest sample. Timings include a **20 ns median** timer cost, measured separately. [Update counts CSV](docs/benchmarks/aapl-latency-counts.csv) · [Percentiles CSV](docs/benchmarks/aapl-latency.csv)

## Try it

Build with CMake 3.20.3 or newer and a C++23 compiler. The fixture prints a bid of 70 shares.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
./build/itch_replay tests/fixtures/multi-symbol.itch ALPHA --book indexed-ladder
```

For multi-config builds, use `build/Release/`. Windows executables end in `.exe`.

For a CLI-only build, configure with `-DBUILD_TESTING=OFF`. Enable the benchmark executables with `-DITCH_BUILD_BENCHMARKS=ON`.

For a real session, extract [Nasdaq's Dec. 30 capture](https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/12302019.NASDAQ_ITCH50.gz) into `data/itch/`. Checkpoint times use Eastern Time.

```sh
./build/itch_replay data/itch/12302019.NASDAQ_ITCH50 AAPL --book indexed-ladder --at 10:00 --at 12:00
```

To replay the capture in dense mode, use `--book indexed-ladder-dense`. This mode buffers the selected symbol's updates and remaps its order references before applying them.

[Reproduce the benchmarks](docs/roadmap.md)
