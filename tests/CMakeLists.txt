INCLUDE(FetchContent)

FETCHCONTENT_DECLARE(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.8.1
)

FETCHCONTENT_MAKEAVAILABLE(Catch2)

ADD_EXECUTABLE(itch_replay_tests
    test_orderbook.cpp
    test_binary_reader.cpp
    test_itch_decoder.cpp
)

TARGET_LINK_LIBRARIES(itch_replay_tests PRIVATE itch_core Catch2::Catch2WithMain)

IF(NOT DEFINED CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    SET_TARGET_PROPERTIES(itch_replay_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
ENDIF()

INCLUDE("${catch2_SOURCE_DIR}/extras/Catch.cmake")
catch_discover_tests(itch_replay_tests)

ADD_TEST(
    NAME itch_replay_dense_cli
    COMMAND itch_replay "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/multi-symbol.itch" ALPHA --book indexed-ladder-dense
)

SET_TESTS_PROPERTIES(itch_replay_dense_cli PROPERTIES PASS_REGULAR_EXPRESSION "BID: 70 shares at 999900")
