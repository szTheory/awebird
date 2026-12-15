set(CONSUMER native-cartridge)
include("${CMAKE_CURRENT_LIST_DIR}/native-relocate-consumer.cmake")

if(NOT EXISTS "${CART}" OR NOT EXISTS "${FIRMWARE}")
  fail("The cartridge relocation check needs its generated cartridge and pinned firmware")
endif()

set(save "${work}/process-sram.bin")

# Each command starts a separate process. The writer exits cleanly after
# closing the exported bytes before the reader imports them in a fresh process.
execute_process(COMMAND "${executable}" write "${CART}" "${FIRMWARE}" "${save}"
  RESULT_VARIABLE status OUTPUT_VARIABLE writer_output ERROR_VARIABLE writer_errors)
if(NOT "${status}" STREQUAL "0")
  fail("Installed writer process failed:\n${writer_output}\n${writer_errors}")
endif()
if(NOT EXISTS "${save}")
  fail("Installed writer did not export SRAM")
endif()
file(SIZE "${save}" save_size)
if(NOT save_size EQUAL 8192)
  fail("Installed writer exported ${save_size} bytes; expected exactly 8192")
endif()

execute_process(COMMAND "${executable}" read "${CART}" "${FIRMWARE}" "${save}"
  RESULT_VARIABLE status OUTPUT_VARIABLE reader_output ERROR_VARIABLE reader_errors)
if(NOT "${status}" STREQUAL "0")
  fail("Fresh installed reader process failed:\n${reader_output}\n${reader_errors}")
endif()
foreach(needle IN ITEMS "Guest progress: saved" "Exported exactly 8192 SRAM bytes")
  string(FIND "${writer_errors}" "${needle}" matched)
  if(matched EQUAL -1)
    fail("Writer output did not include '${needle}':\n${writer_errors}")
  endif()
endforeach()
foreach(needle IN ITEMS "Imported 8192 SRAM bytes" "Guest progress: restored")
  string(FIND "${reader_errors}" "${needle}" matched)
  if(matched EQUAL -1)
    fail("Reader output did not include '${needle}':\n${reader_errors}")
  endif()
endforeach()

message(STATUS "Installed relocated consumer booted firmware, exported 8 KiB SRAM, and restored the guest marker in a fresh process")
file(REMOVE_RECURSE "${work}")
