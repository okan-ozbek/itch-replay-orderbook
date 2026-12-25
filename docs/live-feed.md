# Live feed

## Receive path before the consumer queue

One thread reads the multicast socket and the unicast recovery socket. It validates each datagram, tracks the next sequence expected, and buffers later packets while it requests missing messages. Once it can advance, it calls the ITCH reader inline for each contiguous message. The symbol filter resolves Stock Directory entries before applying displayed orders to the book. Those callbacks borrow packet memory that the receiver can reuse as soon as the callback returns.

The queue hands owned messages to the book thread. A stale or recovered transition travels through the same queue as the data, so a recovered notification follows application of the missing messages.

## Run a live replay

\`\`\`sh
./build/itch_replay --mold-receive 239.255.42.99 41064 ALPHA --interface 127.0.0.1 --receive-buffer 8388608 --request-server 127.0.0.1:41065 --request-window 4 --live
./build/itch_replay --mold-send tests/fixtures/multi-symbol.itch 239.255.42.99 41064 --interface 127.0.0.1 --request-port 41065 --packets-per-second 10000
\`\`\`

Each receive socket reports the requested and granted buffer in bytes. Linux reports the cumulative queue drops carried by \`SO_RXQ_OVFL\`, which the kernel attaches to a subsequent datagram. Winsock reports the drop counter as unavailable. Sequence gaps are reported independently of kernel counters. [Linux socket options](https://www.man7.org/linux/man-pages/man7/socket.7.html) · [Winsock socket options](https://learn.microsoft.com/en-us/windows/desktop/WinSock/sol-socket-socket-options)

The sender accepts either \`--packets-per-second\` or \`--delay-us\`. \`--burst-packets N\` groups sends at the configured average packet rate. An active session sends a heartbeat each second by default. Change the interval with \`--heartbeat-ms\`.

The consumer receives stale, recovered, and unrecoverable events in order. Live quote publication pauses during a gap and resumes with the recovered quote once the contiguous sequence has been applied. An unrecoverable gap includes the missing sequence and the exclusive observed boundary. To resume, start a new synchronized session from a capture or snapshot supplied by the feed.

Add a redundant feed with \`--backup-group\`, optionally specifying \`--backup-port\` and \`--backup-interface\`. Both feeds must carry the same session and sequence space. The receiver takes the first valid copy and discards duplicate sequences. It fails on a session mismatch.

For private replay between these tools, configure \`--reply-packets N\` on the sender and \`--multi-reply\` on the receiver. The sender can answer a range with up to 16 consecutive downstream UDP datagrams, each subject to the normal packet size limit. Standard MoldUDP64 mode uses one reply datagram per request. [Nasdaq MoldUDP64 specification](https://nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/moldudp64.pdf)

## Validate and measure

\`\`\`sh
cmake -S . -B build-tsan -DCMAKE_BUILD_TYPE=Debug -DITCH_ENABLE_TSAN=ON
cmake --build build-tsan --parallel
ctest --test-dir build-tsan --output-on-failure -R 'SPSC|live'
\`\`\`

\`\`\`sh
./build-benchmarks/itch_mold_load data/itch/12302019.NASDAQ_ITCH50 AAPL 8000 32000 128000 0
./build-benchmarks/itch_mold_load data/itch/12302019.NASDAQ_ITCH50 AAPL 32000 --latency --burst 16
\`\`\`

The load sweep uses a frame-aligned prefix up to 32 MiB, which must exceed the 16 MiB retransmission cache. A passing rate completes with file-replay quote parity, zero recovery requests, and zero observed kernel drops where reported. Use achieved message rate to compare pacing on different hosts. Latency mode times from socket return to an eligible quote on the consumer thread and prints nearest-rank p50, p99 and p99.9. The quote after recovery uses the packet that closed the gap.

## Price windows

The ladder window is fixed for the duration of a book. Resting orders in the indexed ladder cache pointers to their price levels. Moving the window would require rebuilding those links and preserving per-level FIFO order while the feed keeps arriving. Both ladder variants already route out-of-window and off-cent prices through the ordered map. Select a base with \`--ladder-base-cents\` for the expected price range, or use the map when prices span several windows.
