INCLUDE(FetchContent)
SET(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "Build Google Benchmark tests" FORCE)
SET(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "Install Google Benchmark" FORCE)
FETCHCONTENT_DECLARE(
    GoogleBenchmark
    GIT_REPOSITORY https://github.com/google/benchmark.git
    GIT_TAG v1.9.4
    GIT_SHALLOW TRUE
)
FETCHCONTENT_MAKEAVAILABLE(GoogleBenchmark)

ADD_EXECUTABLE(itch_replay_bench book_updates.cpp)
TARGET_LINK_LIBRARIES(itch_replay_bench PRIVATE itch_core benchmark::benchmark)
itch_enable_warnings(itch_replay_bench)

ADD_EXECUTABLE(itch_replay_latency book_latency.cpp)
TARGET_LINK_LIBRARIES(itch_replay_latency PRIVATE itch_core benchmark::benchmark)
itch_enable_warnings(itch_replay_latency)

ADD_EXECUTABLE(itch_mold_recovery_latency mold_recovery_latency.cpp)
TARGET_INCLUDE_DIRECTORIES(itch_mold_recovery_latency PRIVATE "${PROJECT_SOURCE_DIR}/tests")
TARGET_LINK_LIBRARIES(itch_mold_recovery_latency PRIVATE itch_core)
itch_enable_warnings(itch_mold_recovery_latency)

ADD_EXECUTABLE(itch_mold_load mold_load.cpp)
TARGET_LINK_LIBRARIES(itch_mold_load PRIVATE itch_core)
itch_enable_warnings(itch_mold_load)

IF(NOT DEFINED CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    SET_TARGET_PROPERTIES(itch_replay_bench itch_replay_latency itch_mold_recovery_latency itch_mold_load PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}"
    )
ENDIF()
