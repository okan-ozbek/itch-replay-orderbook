# Nasdaq ITCH replay and order book

A C++23 tool that replays a Nasdaq TotalView-ITCH 5.0 capture, rebuilds one symbol's displayed order book, and reports the best bid and ask at chosen times.

The original streaming indexed ladder replayed AAPL from the 8.25 GB Nasdaq capture in **857 ms** with a warm file cache. With the summary bitmap, the streaming book applies **43.02 million predecoded updates/s**, or **38.56 million updates/s** when reading the best bid and ask after every update.

## Architecture

![Sequence diagram showing the capture being read in order, filtered by symbol, decoded, and applied to the order book before returning the final best bid and ask.](docs/replay-sequence.svg)

One thread applies updates in feed order using exact integer prices. Replay starts at the beginning so earlier orders are present at later checkpoints. With `--reader read-ahead`, a second thread fills one 4 MiB buffer while replay consumes the other.

In the original file-reader benchmark, double-buffered read-ahead cut warm-cache AAPL replay of the 8.25 GB capture from **1.21 s to 0.67 s**.

## AAPL benchmarks

### Streaming indexed ladder with the summary bitmap

| Workload | Before, linear bitmap scan | After, summary bitmap with top word |
| --- | ---: | ---: |
| Update only | 22.76 ns/update · 43.94M updates/s | 23.25 ns/update · 43.02M updates/s |
| Update plus best bid and ask | 101.94 ns/update · 9.81M updates/s | **25.93 ns/update · 38.56M updates/s** |

Both builds used the same 1,512,179 predecoded AAPL events with original order references. Results are medians of five interleaved Release runs per build pinned to the same logical CPU. Nanoseconds per update are calculated from throughput.

The top word lets `best()` jump directly to the summary word for the best in-grid price. In a separate AAPL comparison, the top-word build took **26.12 ns/update** with both quote reads, compared with **28.62 ns/update** scanning up to 13 summary words. We kept the top word for **9.6% higher throughput** in that workload at a cost of 16 bytes per book.

### Offline dense-reference experiment

The original full-file replay comparison predates the summary bitmap. The times are medians of five alternating warm-cache runs with `--reader read-ahead`. Streaming applied updates as it read the capture. Dense replay took **970 ms**, **13% longer** than streaming, with event buffering and reference remapping included.

The dense indexed ladder applied **83.94 million updates/s** to predecoded AAPL events whose order references had already been remapped to array indices. The timed loop measures book updates only. File reads, decoding, reference remapping, and book construction happen outside the timed loop.

In that experiment, the dense book applied updates **2.26× as fast** as the original-reference indexed ladder at 37.22M updates/s and **2.43× as fast** as the earlier indexed ladder at 34.49M updates/s.

![Original AAPL replay took 857 ms streaming and 970 ms in dense mode. In a later paired benchmark, the summary bitmap changed update-only throughput from 43.94M to 43.02M updates/s and update-plus-quote throughput from 9.81M to 38.56M updates/s.](docs/benchmarks/aapl-throughput-and-replay.svg)

## AMZN ladder window benchmark

Moving the same $500 window to $1,600–$2,100 brought most AMZN prices onto the grid. Both configurations used the same 524,554 predecoded events, including 287,475 adds and replacements. The map ran as a control.

| Metric | Default $0–$500 | Shifted $1,600–$2,100 |
| --- | ---: | ---: |
| On-grid adds and replacements | 349 (0.12%) | **279,781 (97.32%)** |
| Indexed ladder, update only | 62.01 ns/update · 16.13M updates/s | **24.01 ns/update · 41.65M updates/s** |
| Indexed ladder, update plus best bid and ask | 64.48 ns/update · 15.51M updates/s | **27.29 ns/update · 36.64M updates/s** |
| Map, update only | 100.99 ns/update · 9.90M updates/s | 99.52 ns/update · 10.05M updates/s |
| Map, update plus best bid and ask | 104.18 ns/update · 9.60M updates/s | 103.55 ns/update · 9.66M updates/s |

![On AMZN, shifting the $500 grid raised coverage from 0.12% to 97.32%. The indexed ladder rose from 16.13M to 41.65M updates/s for updates alone and from 15.51M to 36.64M updates/s with both quotes.](docs/benchmarks/amzn-ladder-window.svg)

The shifted ladder saved **38.00 ns/update** in the update-only workload and **37.19 ns/update** with both quotes. Results are medians of 10 Release repetitions per case pinned to the same logical CPU, with the window order reversed in the second batch. [Reproduce the AMZN comparison](docs/roadmap.md#compare-amzn-ladder-windows)

## Book implementations

| Book | Why it exists | Predecoded updates/s | Peak book memory |
| --- | --- | ---: | ---: |
| **Map** | Ordered price levels make a straightforward reference book. | 13.01M | 2.55 MiB |
| **Sorted vector** | Tests whether contiguous storage pays off. Adding and removing levels shifts entries. | 5.70M | 2.56 MiB |
| **Price ladder** | Looks up common prices directly and finds occupied levels with a bitmap. A map handles prices outside the grid. | 19.90M | 5.29 MiB |
| **Indexed ladder** | A flat index finds original order references. Resting orders cache their price level, and slot links preserve FIFO order. | 37.22M | 4.80 MiB |
| **Indexed ladder with dense references** | Offline preprocessing assigns array indices to order references for direct slot lookup in the same book. | 83.94M | 6.84 MiB |

These update-only results predate the summary bitmap. They are medians of five single-threaded Release runs on a Ryzen 9 9950X with GCC 13.1. Timed runs use predecoded AAPL updates and exclude reference remapping. Peak memory covers the book and its live allocations.

## AAPL order-update latency

![AAPL order-update latency distribution for all five book configurations. Sample counts are grouped in 20 ns bands.](docs/benchmarks/aapl-latency-distribution.svg)

The curves connect measured 20 ns bins up to 400 ns. The percentile bars use the full sample, including the tail beyond 400 ns.

![AAPL order-update P50, P99, P99.9, and P99.99 for all five book configurations on a logarithmic scale.](docs/benchmarks/aapl-latency-quantiles.svg)

Both charts use 945,115 timings per book from a Release run pinned to one logical CPU. Dense IDs are prepared before timing. Timings include a **20 ns median** timer cost, measured separately. [Update counts CSV](docs/benchmarks/aapl-latency-counts.csv) · [Percentiles CSV](docs/benchmarks/aapl-latency.csv)

## AAPL execute-path profiling

Windows Performance Recorder sampled Zen 5 L1 demand data-cache refills (event `0x43`, unit mask `0xFF`) every 4,096 refills on a Ryzen 9 9950X. The probe replayed the predecoded AAPL updates in feed order on logical CPU 8. An execute-only stack frame identified executions in the shared reduction routine. Of 8,091 execute-path samples, 7,093 had an instruction pointer inside `reduce()`. [Zen 5 event definition](https://github.com/torvalds/linux/blob/master/tools/perf/pmu-events/arch/x86/amdzen5/load-store.json) · [WPR hardware sampling](https://learn.microsoft.com/en-us/windows-hardware/test/wpt/recording-pmu-events#sampling-on-pmc-overflow)

![Ranked AAPL execute-path refill samples inside reduce(). Hash index lookup 1,793 (25.3%), resting-order slot and quantity 1,651 (23.3%), hash erase and backward shifts 1,531 (21.6%), empty-level removal and returns 1,067 (15.0%), FIFO unlink and slot recycling 838 (11.8%), and price-level aggregate update 213 (3.0%).](docs/benchmarks/aapl-execute-refill-samples.svg)

The probe hit its 55-second limit during repeated replay. These shares describe the recorded slice. Counter overflow can record an instruction pointer past the load that triggered the refill, so the results attribute samples to code regions.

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

GitHub Actions builds and tests on Linux and Windows and runs a separate Linux ASan/UBSan job. To enable the sanitizer build locally with a compatible GCC or Clang toolchain, configure with `-DITCH_ENABLE_SANITIZERS=ON`.

For a real session, extract [Nasdaq's Dec. 30 capture](https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/12302019.NASDAQ_ITCH50.gz) into `data/itch/`. Checkpoint times use Eastern Time.

```sh
./build/itch_replay data/itch/12302019.NASDAQ_ITCH50 AAPL --book indexed-ladder --at 10:00 --at 12:00
```

To replay the capture in dense mode, use `--book indexed-ladder-dense`. This mode buffers the selected symbol's updates and remaps its order references before applying them.

Use `--ladder-base-cents 160000` with a ladder book to place its $500 window at $1,600–$2,100. The default window starts at $0. Out-of-window and off-cent prices use the ordered map fallback.

Replay prints diagnostics to standard error. It counts updates that reference an order absent from the book, and reports the zero-length BinaryFILE session marker and the ITCH End of Messages event separately. A capture that ends between frames can still replay successfully. A truncated frame remains an error.

## Replay over UDP multicast

Start the receiver in one terminal and wait for it to print `Joined multicast group`. Run the sender in a second terminal. These commands use the loopback interface on the same machine.

```sh
./build/itch_replay --mold-receive 239.255.42.99 41064 ALPHA --interface 127.0.0.1 --session TEST --timeout-ms 30000
./build/itch_replay --mold-send tests/fixtures/multi-symbol.itch 239.255.42.99 41064 --interface 127.0.0.1 --session TEST
```

The receiver prints `BID: 70 shares at 999900` and `ASK: empty` after the MoldUDP64 End of Session packet. Pass a symbol for captures with a Stock Directory. Omit it for an order-only, single-symbol capture. For multicast over a local network, pass the local IPv4 address of the intended network adapter on each host. The sender uses a multicast TTL of 1.

The sender packs BinaryFILE frames into datagrams of up to 1,400 bytes and starts at sequence 1. Its default session name is `REPLAY`. The receiver learns the session from the first packet unless you pass `--session`. Add `--delay-us N` to pace data packets for larger captures. The receiver defaults to a 10-second receive timeout.

### Recover a dropped packet

Start the receiver with the sender's unicast request address and port, then run the sender. `--drop-packet 1` skips the first data datagram on multicast while retaining its messages for re-requests.

```sh
./build/itch_replay --mold-receive 239.255.42.99 41064 ALPHA --interface 127.0.0.1 --session TEST --timeout-ms 30000 --request-server 127.0.0.1:41065
./build/itch_replay --mold-send tests/fixtures/multi-symbol.itch 239.255.42.99 41064 --interface 127.0.0.1 --session TEST --request-port 41065 --drop-packet 1
```

End of Session exposes the gap in this fixture. The receiver requests the six missing messages over unicast, then finishes with the same 70-share bid as file replay. During recovery it holds later multicast packets until earlier messages arrive. It exits with an error if the gap remains unresolved for the receive timeout. A receiver without a request server exits as soon as it sees a gap. [Nasdaq MoldUDP64 specification](https://nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/moldudp64.pdf)

The sender keeps the latest 16 MiB of message blocks for retransmission and serves requests for two seconds after End of Session. The receiver buffers up to 4 MiB of out-of-order message blocks and requests any additional missing messages as it works through the gap.

### Profile gap recovery

```sh
./build-benchmarks/itch_mold_recovery_latency tests/fixtures/multi-symbol.itch 400 8 --compare
./build-benchmarks/itch_mold_recovery_latency tests/fixtures/multi-symbol.itch 200 64 --queued 24 --compare
```

The loopback relay drops a consecutive burst and reverses the next two packets. Each trial checks the final best quotes and resting orders against file replay. The comparison varies the number of requests in flight and the packet storage independently.

On Windows Release loopback, the eight-packet burst produced these results across 400 trials per configuration. All latencies are in microseconds.

| Request window | Storage | p50 recovery | p95 recovery | p99 recovery |
| ---: | --- | ---: | ---: | ---: |
| 1 | Heap | 241.6 | 334.8 | 398.0 |
| 4 | Heap | 121.9 | 208.5 | 246.3 |
| 1 | Ring | 239.8 | 366.4 | 429.8 |
| 4 | Ring | 122.1 | 205.9 | 260.1 |

With heap storage, increasing the window from one to four cut median socket wait from 138.2 to 39.0 µs. Median request preparation and send time fell from 89.2 to 71.0 µs, while applying the recovered and queued updates took 6.6 and 5.9 µs, respectively. The median of each trial's mean reply turnaround rose from 17.4 to 28.4 µs as requests overlapped. Median request count rose from eight to nine.

With 64 drops and 24 additional queued packets, four requests in flight cut heap-storage p99 from 2,013.3 to 861.0 µs across 200 trials per configuration. At a window of one, the ring cut median sender allocations from 182 to 91 and receiver allocations from 52 to 26. Both modes copied 124,848 sender bytes and 35,664 receiver bytes per median trial. Median receiver storage time fell from 16.6 to 9.0 µs, while sender storage time rose from 94.7 to 135.0 µs. With four requests in flight, p99 was 861.0 µs with heap storage and 858.6 µs with the ring.

The normal replay commands use one request in flight and heap storage. `--compare` exercises both request windows and storage modes. Four in flight is the stronger candidate for an on-network trial. The ring trades roughly 20 MiB in packet slots across sender and receiver for fewer per-packet allocations.

[Build and profile recovery](docs/roadmap.md#compare-request-windows-and-packet-storage)

[Reproduce the benchmarks](docs/roadmap.md)
