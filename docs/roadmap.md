# Build roadmap

## 1. Replay one fixture through the map book

Set up a C++23 CMake project with a replay CLI and Catch2 tests registered with CTest. Add a BinaryFILE reader, decode the stock-directory, add-order, and execution records used by the fixture, and replay them through a `std::map` of price levels on each side.

**Done when** the CLI prints the final quote from [the worked example](replay-basics.md) and a test checks both sides of that quote.

## 2. Complete the reference replay

Add the remaining displayed-order updates, including attributed adds, executions with a reported price, cancels, deletes, and replaces. Test partial fills, removal of an empty price level, replacement of an order ID, and truncated input. Stream a public Nasdaq capture from the start and record message counts and book snapshots during the session.

**Done when** the map book passes hand-checked fixtures and produces repeatable results on a documented capture. Record the capture filename and checksum so someone else can use the same input. [Nasdaq sample archive](https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/)

Store the December 30, 2019 capture at `data/itch/12302019.NASDAQ_ITCH50.gz` (3,524,013,057 bytes). Git ignores `data/itch/`, which holds the archive and any extracted copy. The small Catch2 fixtures live in `tests/fixtures/`. [Download the Nasdaq capture](https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/12302019.NASDAQ_ITCH50.gz)

The archive passed gzip integrity validation. The SHA-256 computed from the downloaded archive is `ef03df46a27e6bda4dead017f84c2e3979df7211f02c7868b51d53fceb99c689`. Nasdaq's published MD5 link returned HTTP 404.

Extract the archive into `data/itch/` before running the CLI. To stream the session from the start and print the final quote for `AAPL`, run `itch_replay data/itch/12302019.NASDAQ_ITCH50 AAPL` from the repository root using the built executable. The Stock Directory supplies the stock locate, and replay keeps a book only for the selected symbol.

Use `--at` once per checkpoint to print the best bid, best ask, and their displayed share quantities during the session.

```text
itch_replay data/itch/12302019.NASDAQ_ITCH50 AAPL --at 10:00 --at 12:00
```

Enter Nasdaq feed times in Eastern time as `HH:MM` or `HH:MM:SS`. Each checkpoint includes every update at or before that time. The CLI prints checkpoints in chronological order, followed by the final quote. Checkpoint runs display prices in dollars with four decimal places and require chronologically ordered timestamps.

## 3. Add two alternatives behind the same book interface

| Implementation | Price-level storage | Question to test |
| --- | --- | --- |
| `map` | `std::map` on each side | What does the straightforward baseline cost? |
| `sorted-vector` | A sorted vector of active price levels on each side | Does contiguous storage make up for shifting elements when levels appear or disappear? |
| `price-ladder` | Direct indexing over a bounded price range, an occupancy bitmap, and an ordered fallback outside that range | When does direct indexing pay for the memory it uses? |

Share the order-ID index, decoded events, and output format. Compare each alternative with the map after every event on small test traces and at checkpoints on real data.

The replay CLI defaults to the map book. Use `--book sorted-vector` or `--book price-ladder` on a symbol replay to select another book. All three use the same order-ID index and order rules. The ladder uses one-cent slots from $0 through $500 on each side. Its ordered fallback handles prices outside the range and prices between slots.

```sh
itch_replay data/itch/12302019.NASDAQ_ITCH50 AAPL --book price-ladder --at 10:00 --at 12:00
```

**Done when** all three agree on displayed orders, price-level quantities, and best bid and ask.

### Indexed ladder

Select `--book indexed-ladder` to use the ladder with pooled order slots and a flat order-reference index. Each price level links its orders in arrival order and keeps a running share total. An execution, cancel, or delete can reach its order directly and remove it without shifting other orders at that price. The book rejects a second add for an already active reference.

## 4. Measure and document the trade-offs

Use a separate Google Benchmark target. Measure decoding alone, book updates on the same predecoded events, and in-memory replay from framed bytes to book updates. Give every book the same starting state and input. Keep disk reads and snapshot output outside these timings.

Use repeated Release runs on the same machine. Compare real session windows and synthetic workloads with dense and sparse price levels. Report median messages per second, variation between runs, and peak memory per implementation. Save the raw results and record the benchmark commands, capture, CPU, and compiler.

**Done when** someone can clone the repository, run the tests and fixture demo, and reproduce the three-way comparison.

### Compare book implementations on AAPL

Enable the optional Google Benchmark target in a Release build.

```sh
cmake -S . -B build-benchmarks -DCMAKE_BUILD_TYPE=Release -DITCH_BUILD_BENCHMARKS=ON
cmake --build build-benchmarks --config Release --target itch_replay_bench
```

Run the benchmark from the repository root with the extracted capture and a symbol. Use `build-benchmarks/Release/` for the executable when using a multi-configuration generator such as Visual Studio.

```sh
build-benchmarks/itch_replay_bench data/itch/12302019.NASDAQ_ITCH50 AAPL --benchmark_repetitions=5 --benchmark_min_time=1s --benchmark_enable_random_interleaving=true --benchmark_out=data/itch/all-book-updates.json --benchmark_out_format=json
```

The benchmark decodes the chosen symbol's ITCH messages into order events once before timing. Each iteration starts with an empty book and applies the same sequence of events. Each run uses one thread, and interleaving mixes the repetitions. Compare the median `items_per_second` for each book. File reads, decoding, book construction and destruction, and quote printing are outside the timed loop. Use `--benchmark_filter=book_updates/map` to time the map by itself.

`peak_book_bytes` combines the size of the book object with the maximum live heap bytes requested by its containers and order-ID index. A separate untimed replay measures the allocations for each book. The shared decoded events, allocator overhead, and the rest of the process are outside that measurement.

### Compare the frame readers

The replay and inspection CLI default to the block reader. It reads 4 MiB at a time and carries an unfinished frame into the next block. All readers stop delivering frames at a zero-length end marker. The block reader may read beyond that marker within the same block.

Use `--reader read-ahead` with a regular file to try two 4 MiB buffers. A reader thread fills one buffer while the replay thread parses and applies the other. The replay still delivers frames in file order. Symbol replays that print only the final quote skip the per-frame checkpoint check.

Build `itch_replay` in Release mode and run the indexed ladder on the same extracted capture with each reader. For example, from PowerShell in the repository root:

```powershell
$capture = '.\data\itch\12302019.NASDAQ_ITCH50'
$replay = '.\cmake-build-debug\benchmark-release\itch_replay.exe'
Measure-Command { & $replay $capture AAPL --book indexed-ladder --reader per-frame }
Measure-Command { & $replay $capture AAPL --book indexed-ladder --reader block }
Measure-Command { & $replay $capture AAPL --book indexed-ladder --reader read-ahead }
```

Warm up both readers, alternate their run order, and compare median wall-clock times. Use `--at` on each replay to compare intraday quotes, or run `--inspect <itch-file> --reader block` and `--inspect <itch-file> --reader per-frame` to compare message counts.
