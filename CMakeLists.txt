CMAKE_MINIMUM_REQUIRED(VERSION 3.20.3)

PROJECT(itch_replay_orderbook LANGUAGES CXX)

FIND_PACKAGE(Threads REQUIRED)
INCLUDE(CTest)

OPTION(ITCH_BUILD_BENCHMARKS "Build the ITCH replay benchmarks" OFF)

ADD_LIBRARY(itch_core STATIC
    src/feed/binary_reader.cpp
    src/feed/decode_order_event.cpp
    src/feed/itch_decoder.cpp
    src/orderbook/order_event.cpp
    src/replay/inspect.cpp
    src/replay/replay.cpp
)

TARGET_COMPILE_FEATURES(itch_core PUBLIC cxx_std_23)
TARGET_INCLUDE_DIRECTORIES(itch_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
TARGET_LINK_LIBRARIES(itch_core PUBLIC Threads::Threads)

ADD_EXECUTABLE(itch_replay
    app/main.cpp
    app/cli_options.cpp
    app/output.cpp
)
TARGET_LINK_LIBRARIES(itch_replay PRIVATE itch_core)

IF(BUILD_TESTING)
    ADD_SUBDIRECTORY(tests)
ENDIF()

IF(ITCH_BUILD_BENCHMARKS)
    ADD_SUBDIRECTORY(benchmarks)
ENDIF()
