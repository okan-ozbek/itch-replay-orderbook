EXECUTE_PROCESS(
    COMMAND "${REPLAY}" "${CMAKE_CURRENT_LIST_DIR}/fixtures/multi-symbol.itch" ALPHA --book indexed-ladder-dense
    RESULT_VARIABLE replay_result
    OUTPUT_VARIABLE replay_output
    ERROR_VARIABLE replay_error
)

IF(NOT replay_result STREQUAL "0" OR NOT replay_output MATCHES "BID: 70 shares at 999900")
    MESSAGE(FATAL_ERROR "Dense replay check failed (exit ${replay_result})\n${replay_output}${replay_error}")
ENDIF()
