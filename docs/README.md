# C++23 ITCH replay and order book

Build a command-line program that reads a recorded Nasdaq TotalView-ITCH 5.0 feed and reconstructs the displayed limit order book. Then replay the same data through three book implementations and measure how their speed and memory use change with the workload.

Start with [Replay basics](replay-basics.md) to walk through one order from add to execution. Use the [Roadmap](roadmap.md) to build the first demo and work toward the comparison.

## What the first version does

Read a small binary fixture for one symbol, replay its records in file order, and print the final best bid and ask with their displayed quantities. Use one thread and a simple `std::map` book. The same fixture should run as an automated test.

## Project tools

- **C++23 and CMake presets** for the engine and CLI. CLion can open the CMake project once the build files exist.
- **Catch2 v3 and CTest** for parser, book, and replay tests.
- **Google Benchmark** for repeatable measurements of decoding, book updates, and the in-memory replay pipeline.

The project focuses on offline replay. Live connectivity, order entry, and strategy simulation are outside the first release.

[Catch2 CMake integration](https://github.com/catchorg/Catch2/blob/devel/docs/cmake-integration.md) · [Google Benchmark user guide](https://github.com/google/benchmark/blob/main/docs/user_guide.md)
