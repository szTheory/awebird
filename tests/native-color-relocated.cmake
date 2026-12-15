set(CONSUMER native-color)
include("${CMAKE_CURRENT_LIST_DIR}/native-relocate-consumer.cmake")

# Each call is a separate consumer process. These need only SPHINX firmware.
function(run_sram)
  execute_process(COMMAND "${executable}" ${ARGN}
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
  if(NOT "${status}" STREQUAL "0")
    fail("Installed Color SRAM ${ARGV0} failed (${status}):\n${output}\n${errors}")
  endif()
endfunction()

# Admission and refusal first: the restore only counts when these pass.
run_sram(sram-check "${COLOR_SRAM_CART}" "${SPHINX}" "${CART}")
message(STATUS "Color SRAM admission and refusal checks passed")

# The test host runs sram-empty, sram-write and sram-read as fresh processes and
# binds the backing to its identity. It locks with fcntl.
if(CMAKE_HOST_UNIX)
  execute_process(COMMAND "${PYTHON}" -B "${SOURCE}/tests/color-sram-host.py"
    "${executable}" "${COLOR_SRAM_CART}" "${COLOR_SRAM_OTHER_CART}" "${SPHINX}" "${work}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
  if(NOT "${status}" STREQUAL "0")
    fail("Installed Color SRAM restore failed (${status}):\n${output}\n${errors}")
  endif()
  message(STATUS "${output}")
else()
  message(STATUS "Color SRAM restore and backing isolation skipped: the test host needs fcntl")
endif()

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
