# Reproduce the benchmarks

## Setup

Extract [Nasdaq's Dec. 30, 2019 capture](https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/12302019.NASDAQ_ITCH50.gz) into `data/itch/`. The archive SHA-256 is `ef03df46a27e6bda4dead017f84c2e3979df7211f02c7868b51d53fceb99c689`.

```sh
cmake -S . -B build-benchmarks -DCMAKE_BUILD_TYPE=Release -DITCH_BUILD_BENCHMARKS=ON
cmake --build build-benchmarks --config Release --target itch_replay itch_replay_bench itch_replay_latency
```

For multi-config builds, use `build-benchmarks/Release/`. Windows executables end in `.exe`.

## Compare book implementations on AAPL

```sh
./build-benchmarks/itch_replay_bench data/itch/12302019.NASDAQ_ITCH50 AAPL --benchmark_repetitions=5 --benchmark_min_time=1s --benchmark_enable_random_interleaving=true
```

Compare median `items_per_second` on the same predecoded events. `peak_book_bytes` covers the book object and its peak live allocations, measured in a separate pass.

## Measure per-order latency

```sh
./build-benchmarks/itch_replay_latency data/itch/12302019.NASDAQ_ITCH50 AAPL --counts data/itch/aapl-latency-counts.csv > data/itch/aapl-latency.csv
python benchmarks/plot_latency.py data/itch/aapl-latency.csv data/itch/aapl-latency-counts.csv data/itch
```

The collector times one in eight updates across five passes while applying every event. On x86-64 it uses RDTSCP and an invariant timestamp counter. The CSV includes an empty timing measurement for reference.

## Compare the frame readers

```powershell
$capture = 'data/itch/12302019.NASDAQ_ITCH50'
$replay = './build-benchmarks/itch_replay.exe'
foreach ($reader in 'per-frame', 'block', 'read-ahead') {
    Measure-Command { & $replay $capture AAPL --book indexed-ladder --reader $reader }
}
```

Warm up each reader, alternate the order over repeated runs, and compare median wall time. Add `--at 10:00 --at 12:00` to check quote parity separately. Checkpoints use Eastern Time.
