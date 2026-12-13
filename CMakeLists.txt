CMAKE_MINIMUM_REQUIRED(VERSION 3.10)

PROJECT(itch_replay_orderbook LANGUAGES CXX)

ADD_EXECUTABLE(
    itch_replay
    app/main.cpp
    include/orderbook.h
    src/orderbook.cpp
)

TARGET_COMPILE_FEATURES(itch_replay PRIVATE cxx_std_23)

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
)
TARGET_COMPILE_FEATURES(itch_replay_tests PRIVATE cxx_std_23)
TARGET_LINK_LIBRARIES(itch_replay_tests PRIVATE Catch2::Catch2WithMain)

INCLUDE(CTest)
INCLUDE("${catch2_SOURCE_DIR}/extras/Catch.cmake")
catch_discover_tests(itch_replay_tests)