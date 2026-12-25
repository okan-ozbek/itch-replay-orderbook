CMAKE_MINIMUM_REQUIRED(VERSION 3.20.3)

PROJECT(itch_replay_orderbook LANGUAGES CXX)

FIND_PACKAGE(Threads REQUIRED)
INCLUDE(CTest)

OPTION(ITCH_BUILD_BENCHMARKS "Build the ITCH replay benchmarks" OFF)
OPTION(ITCH_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
OPTION(ITCH_ENABLE_TSAN "Enable ThreadSanitizer" OFF)

FUNCTION(itch_enable_warnings target)
    IF(MSVC)
        TARGET_COMPILE_OPTIONS(${target} PRIVATE /W4)
    ELSEIF(CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
        TARGET_COMPILE_OPTIONS(${target} PRIVATE -Wall -Wextra -Wpedantic -Wconversion)
    ENDIF()
ENDFUNCTION()

ADD_LIBRARY(itch_core STATIC
    src/feed/binary_reader.cpp
    src/feed/decode_order_event.cpp
    src/feed/itch_decoder.cpp
    src/feed/mold_udp64.cpp
    src/feed/mold_udp64_multicast.cpp
    src/orderbook/order_event.cpp
    src/replay/inspect.cpp
    src/replay/replay.cpp
)

TARGET_COMPILE_FEATURES(itch_core PUBLIC cxx_std_23)
TARGET_INCLUDE_DIRECTORIES(itch_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
TARGET_LINK_LIBRARIES(itch_core PUBLIC Threads::Threads)
IF(WIN32)
    TARGET_LINK_LIBRARIES(itch_core PRIVATE ws2_32)
ENDIF()
itch_enable_warnings(itch_core)

IF(ITCH_ENABLE_TSAN)
    IF(ITCH_ENABLE_SANITIZERS OR MSVC OR WIN32 OR NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
        MESSAGE(FATAL_ERROR "ThreadSanitizer needs a supported Unix-like target and a separate build")
    ENDIF()
    TARGET_COMPILE_OPTIONS(itch_core PUBLIC -fsanitize=thread -fno-omit-frame-pointer -g)
    TARGET_LINK_OPTIONS(itch_core INTERFACE -fsanitize=thread)
ENDIF()

IF(ITCH_ENABLE_SANITIZERS)
    IF(MSVC OR NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
        MESSAGE(FATAL_ERROR "ITCH_ENABLE_SANITIZERS requires a GNU-compatible GCC or Clang driver with ASan and UBSan")
    ENDIF()

    # Instrument the core and its consumers, and link the runtimes into the final executables.
    TARGET_COMPILE_OPTIONS(itch_core PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
    TARGET_LINK_OPTIONS(itch_core INTERFACE -fsanitize=address,undefined)
ENDIF()

ADD_EXECUTABLE(itch_replay
    app/main.cpp
    app/cli_options.cpp
    app/output.cpp
)
TARGET_LINK_LIBRARIES(itch_replay PRIVATE itch_core)
itch_enable_warnings(itch_replay)

IF(BUILD_TESTING)
    ADD_SUBDIRECTORY(tests)
ENDIF()

IF(ITCH_BUILD_BENCHMARKS)
    ADD_SUBDIRECTORY(benchmarks)
ENDIF()
