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
    test_mold_udp64.cpp
)

TARGET_LINK_LIBRARIES(itch_replay_tests PRIVATE itch_core Catch2::Catch2WithMain)
itch_enable_warnings(itch_replay_tests)

IF(NOT DEFINED CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    SET_TARGET_PROPERTIES(itch_replay_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
ENDIF()

INCLUDE("${catch2_SOURCE_DIR}/extras/Catch.cmake")
CONFIGURE_FILE(fixtures/multi-symbol.itch fixtures/multi-symbol.itch COPYONLY)
CONFIGURE_FILE(fixtures/add-execute.itch fixtures/add-execute.itch COPYONLY)
catch_discover_tests(itch_replay_tests)

ADD_TEST(
    NAME itch_replay_dense_cli
    COMMAND "${CMAKE_COMMAND}" "-DREPLAY=$<TARGET_FILE:itch_replay>" -P "${CMAKE_CURRENT_SOURCE_DIR}/check_dense_cli.cmake"
)
