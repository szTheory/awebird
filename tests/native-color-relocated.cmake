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

set(save "${work}/color-sram.bin")
run_sram(sram-empty "${COLOR_SRAM_CART}" "${SPHINX}")
run_sram(sram-write "${COLOR_SRAM_CART}" "${SPHINX}" "${save}")
file(SIZE "${save}" save_size)
if(NOT save_size EQUAL 8192)
  fail("Color SRAM save holds ${save_size} bytes, expected 8192")
endif()
run_sram(sram-read "${COLOR_SRAM_CART}" "${SPHINX}" "${save}")
message(STATUS "Color SRAM restored in a fresh process")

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
