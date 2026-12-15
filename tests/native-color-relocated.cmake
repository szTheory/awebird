set(CONSUMER native-color)
include("${CMAKE_CURRENT_LIST_DIR}/native-relocate-consumer.cmake")

if(ASWAN)
  execute_process(COMMAND "${executable}" diagnostic "${CART}" "${SPHINX}" "${ASWAN}" "${SRAM_CART}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
  if(NOT "${status}" STREQUAL "0")
    fail("Installed Color diagnostic failed:\n${output}\n${errors}")
  endif()
  message(STATUS "${errors}The Color diagnostic matched every RGB24 pixel and preserved output guards")
endif()

if(ROM)
  execute_process(COMMAND "${PYTHON}" -B "${SOURCE}/tests/libretro-wondersnake.py"
    "${executable}" "${ROM}" --native --sphinx "${SPHINX}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
  if(NOT "${status}" STREQUAL "0")
    fail("Installed Wondersnake replay failed:\n${output}\n${errors}")
  endif()
  message(STATUS "${output}")
endif()
file(REMOVE_RECURSE "${work}")
