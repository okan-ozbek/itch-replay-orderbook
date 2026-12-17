CMAKE_MINIMUM_REQUIRED(VERSION 3.10)

PROJECT(itch_replay_orderbook LANGUAGES CXX)

FIND_PACKAGE(Threads REQUIRED)

SET(ITCH_REPLAY_SOURCES
    src/feed/binary_reader.cpp
    src/feed/decode_order_event.cpp
    src/feed/itch_decoder.cpp
    src/orderbook/order_event.cpp
    src/replay/inspect.cpp
    src/replay/replay.cpp
)

ADD_EXECUTABLE(
    itch_replay
    app/main.cpp
    app/cli_options.cpp
    app/output.cpp
    include/itch/orderbook/orderbook.h
    ${ITCH_REPLAY_SOURCES}
)

TARGET_COMPILE_FEATURES(itch_replay PRIVATE cxx_std_23)
TARGET_INCLUDE_DIRECTORIES(itch_replay PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
TARGET_LINK_LIBRARIES(itch_replay PRIVATE Threads::Threads)

INCLUDE(FetchContent)
FETCHCONTENT_DECLARE(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.8.1
)
FETCHCONTENT_MAKEAVAILABLE(Catch2)

ADD_EXECUTABLE(
    itch_replay_tests
    tests/test_orderbook.cpp
    tests/test_binary_reader.cpp
    tests/test_itch_decoder.cpp
    ${ITCH_REPLAY_SOURCES}
)
TARGET_COMPILE_FEATURES(itch_replay_tests PRIVATE cxx_std_23)
TARGET_INCLUDE_DIRECTORIES(itch_replay_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
TARGET_LINK_LIBRARIES(itch_replay_tests PRIVATE Catch2::Catch2WithMain Threads::Threads)

INCLUDE(CTest)
INCLUDE("${catch2_SOURCE_DIR}/extras/Catch.cmake")
catch_discover_tests(itch_replay_tests)

IF(BUILD_TESTING)
    ADD_TEST(
        NAME itch_replay_dense_cli
        COMMAND itch_replay "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/multi-symbol.itch" ALPHA --book indexed-ladder-dense
    )
    SET_TESTS_PROPERTIES(itch_replay_dense_cli PROPERTIES PASS_REGULAR_EXPRESSION "BID: 70 shares at 999900")
ENDIF()

OPTION(ITCH_BUILD_BENCHMARKS "Build the ITCH replay benchmarks" OFF)

IF(ITCH_BUILD_BENCHMARKS)
    SET(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "Build Google Benchmark tests" FORCE)
    SET(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "Install Google Benchmark" FORCE)
    FETCHCONTENT_DECLARE(
        GoogleBenchmark
        GIT_REPOSITORY https://github.com/google/benchmark.git
        GIT_TAG v1.9.4
        GIT_SHALLOW TRUE
    )
    FETCHCONTENT_MAKEAVAILABLE(GoogleBenchmark)

    ADD_EXECUTABLE(
        itch_replay_bench
        benchmarks/book_updates.cpp
        ${ITCH_REPLAY_SOURCES}
    )

    TARGET_COMPILE_FEATURES(itch_replay_bench PRIVATE cxx_std_23)
    TARGET_INCLUDE_DIRECTORIES(itch_replay_bench PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    TARGET_LINK_LIBRARIES(itch_replay_bench PRIVATE benchmark::benchmark Threads::Threads)

    ADD_EXECUTABLE(
        itch_replay_latency
        benchmarks/book_latency.cpp
        ${ITCH_REPLAY_SOURCES}
    )

    TARGET_COMPILE_FEATURES(itch_replay_latency PRIVATE cxx_std_23)
    TARGET_INCLUDE_DIRECTORIES(itch_replay_latency PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    TARGET_LINK_LIBRARIES(itch_replay_latency PRIVATE benchmark::benchmark Threads::Threads)
ENDIF()
