# Reproduce the benchmarks

## Setup

Extract [Nasdaq's Dec. 30, 2019 capture](https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/12302019.NASDAQ_ITCH50.gz) into `data/itch/`. The archive SHA-256 is `ef03df46a27e6bda4dead017f84c2e3979df7211f02c7868b51d53fceb99c689`.

```sh
cmake -S . -B build-benchmarks -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DITCH_BUILD_BENCHMARKS=ON
cmake --build build-benchmarks --config Release --target itch_replay itch_replay_bench itch_replay_latency
```

For multi-config builds, use `build-benchmarks/Release/`. Windows executables end in `.exe`.

## Compare book implementations on AAPL

```sh
./build-benchmarks/itch_replay_bench data/itch/12302019.NASDAQ_ITCH50 AAPL \
  --benchmark_filter='^book_updates/' \
  --benchmark_repetitions=5 --benchmark_min_time=1s --benchmark_enable_random_interleaving=true
```

Compare median `items_per_second` on the same predecoded events. `peak_book_bytes` covers the book object and its peak live allocations, measured in a separate pass.

The `book_updates/indexed-ladder` case uses the capture's order references. The `book_updates/indexed-ladder-dense` case remaps them to array indices before timing starts. Both use the same book with cached price levels. File reads, decoding, reference remapping, and book construction are outside the timed update loop. Peak book memory excludes the decoded event buffer and the temporary reference map.

## Measure update plus quote

```sh
./build-benchmarks/itch_replay_bench data/itch/12302019.NASDAQ_ITCH50 AAPL \
  --benchmark_filter='^book_(updates|updates_and_quotes)/(map|indexed-ladder)(/real_time)?$' \
  --benchmark_repetitions=5 --benchmark_min_time=1s --benchmark_enable_random_interleaving=true
```

The `book_updates_and_quotes` cases call `best()` for both sides after every update, using the same predecoded events and original order references as their `book_updates` baselines. `items_per_second` counts updates. For each book, divide one billion by the median `items_per_second` for each case and subtract the update-only result from the update-plus-quote result. The difference estimates the added nanoseconds per update to read and consume both quotes in this workload.

## Compare AMZN ladder windows

```sh
for base in 0 160000 160000 0; do
  ./build-benchmarks/itch_replay_bench data/itch/12302019.NASDAQ_ITCH50 AMZN \
    --ladder-base-cents "$base" \
    --benchmark_filter='^book_(updates|updates_and_quotes)/(map|indexed-ladder)(/real_time)?$' \
    --benchmark_repetitions=5 --benchmark_min_time=1s --benchmark_enable_random_interleaving=true
done
```

`--ladder-base-cents` moves the $500 window while keeping the number of grid slots fixed. The benchmark reports how many adds and replacements fall on the grid. The map cases run as a control on the same events. The flag also works with the replay and latency executables when running a ladder book.

## Measure per-order latency

```sh
./build-benchmarks/itch_replay_latency data/itch/12302019.NASDAQ_ITCH50 AAPL --counts data/itch/aapl-latency-counts.csv > data/itch/aapl-latency.csv
python benchmarks/plot_latency.py data/itch/aapl-latency.csv data/itch/aapl-latency-counts.csv data/itch
```

The collector times one in eight updates across five passes while applying every event. It reports nearest-rank P50, P99, P99.9, and P99.99 from the measured samples. Dense references are precomputed before sampling. On x86-64 it uses RDTSCP and an invariant timestamp counter. The CSV includes the empty timing measurement and sample count for each percentile.

## Measure MoldUDP64 gap recovery latency

Use the checked-in fixture and a Release build. The default comparison uses 1, 3, and 8 consecutive drops with 200 measured trials per burst size.

```sh
cmake -S . -B build-benchmarks -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DITCH_BUILD_BENCHMARKS=ON
cmake --build build-benchmarks --config Release --target itch_mold_recovery_latency
./build-benchmarks/itch_mold_recovery_latency tests/fixtures/multi-symbol.itch 200 1 3 8
```

Pass the sample count first, followed by any burst sizes you want to compare. The relay starts dropping at data packet 2 and delivers the two packets after the burst in reverse order. All cases use the same order updates and vary the padding within the burst. Burst sizes are limited by the sender's replay cache.

Each sample starts when the receiver detects the gap and ends when it has applied messages through the highest sequence observed during recovery. The interval covers unicast re-requests and applying the queued messages. The benchmark runs five warm-up trials per burst, rotates the order of the measured cases, and prints nearest-rank p50, p95, and p99 in microseconds.

Every trial checks the final best quotes and both populated price levels against file replay. A transport or book mismatch ends the run with an error.

### Compare request windows and packet storage

```sh
./build-benchmarks/itch_mold_recovery_latency tests/fixtures/multi-symbol.itch 400 8 --compare > docs/benchmarks/mold-recovery-8.csv
./build-benchmarks/itch_mold_recovery_latency tests/fixtures/multi-symbol.itch 200 64 --queued 24 --compare > docs/benchmarks/mold-recovery-64-queued24.csv
python -B benchmarks/plot_mold_recovery.py docs/benchmarks/mold-recovery-8.csv docs/benchmarks/mold-recovery-64-queued24.csv docs/benchmarks
```

The plot script uses the Python 3.10+ standard library and writes both README SVGs.

`--compare` interleaves four configurations using one or four in-flight requests and heap or ring-backed packet storage. The four-request mode reserves non-overlapping sequence ranges and re-requests a range's remaining messages after a partial reply. `--queued` appends later packets after the reordered pair to exercise the receiver's pending storage.

The CSV reports gap recovery, request preparation and send time, socket wait, and time applying the book's updates. Reply turnaround runs from the last successful send of a range to the matching unicast datagram. The turnaround metric takes percentiles over the per-trial mean of matched replies. With requests in flight together, individual turnaround intervals can overlap.

The storage counters cover sender cache and receiver pending-packet insertion. They report time spent storing packets, packet counts, per-packet heap allocations, and payload bytes copied. Ring mode reserves slots before replay and retains heap fallback for larger packets or exhausted slots. Both modes retain the ordered indexes and copy retained payloads. Storage setup and the sender's shutdown wait are outside the gap timer.

## Compare the frame readers

```powershell
$capture = 'data/itch/12302019.NASDAQ_ITCH50'
$replay = './build-benchmarks/itch_replay.exe'
foreach ($reader in 'per-frame', 'block', 'read-ahead') {
    Measure-Command { & $replay $capture AAPL --book indexed-ladder --reader $reader }
}
```

Warm up each reader, alternate the order over repeated runs, and compare median wall time. Add `--at 10:00 --at 12:00` to check quote parity separately. Checkpoints use Eastern Time.

To compare full-file streaming and dense replay, keep `--reader read-ahead` fixed and alternate `--book indexed-ladder` and `--book indexed-ladder-dense`. Take five measurements per mode after warming the file cache. Each process reads the capture, and dense mode buffers and remaps the selected updates during the measurement.

## Run the book and latency suite together

```powershell
./benchmarks/run_book_suite.ps1 -BuildDirectory ./build-benchmarks -Capture ./data/itch/12302019.NASDAQ_ITCH50 -OutputDirectory ./build-benchmarks/book-profile -Cpu 8
```

The script records the Git revision and build with the results. It runs every registered AAPL update benchmark, both AMZN ladder windows with the map control, and the per-update latency collector. For a separate CPU sampling trace, add `-Trace` in an elevated PowerShell. Open the ETL in Windows Performance Analyzer and filter CPU samples to `itch_replay_latency.exe`. The untraced CSV is the latency reference. Sampled stacks identify where CPU time accumulates, while the CSV describes the measured latency distribution. [Windows Performance Recorder command-line options](https://learn.microsoft.com/en-us/windows-hardware/test/wpt/wpr-command-line-options)
