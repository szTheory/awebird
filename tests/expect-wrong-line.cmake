execute_process(COMMAND "${RUNNER}" "${LANDSCAPE}" "${PORTRAIT}"
  RESULT_VARIABLE result ERROR_VARIABLE error)
if(NOT result EQUAL 1 OR NOT error MATCHES "line IRQ marker at \\(55,40\\): expected 255, got 170")
  message(FATAL_ERROR "Wrong-line mutant failed for the wrong reason (exit ${result}): ${error}")
endif()
message(STATUS "Independent scanline oracle rejected the delayed IRQ")
