set(work "${BUILD}/native-cartridge-relocation")
set(stage "${work}/stage")
set(prefix "${work}/relocated")
set(consumer "${work}/consumer")

function(fail message)
  file(REMOVE_RECURSE "${work}")
  message(FATAL_ERROR "${message}")
endfunction()

if(NOT EXISTS "${CART}" OR NOT EXISTS "${FIRMWARE}")
  fail("The cartridge relocation check needs its generated cartridge and pinned firmware")
endif()

# Install into a temporary prefix, then move it before configuring the consumer.
# This catches source/build-tree paths accidentally embedded in the package.
file(REMOVE_RECURSE "${work}")
file(MAKE_DIRECTORY "${consumer}")
execute_process(
  COMMAND "${CMAKE_COMMAND}" --install "${BUILD}" --prefix "${stage}" --config "${CONFIG}"
  RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT "${status}" STREQUAL "0")
  fail("Install failed:\n${output}\n${errors}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E rename "${stage}" "${prefix}"
  RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT "${status}" STREQUAL "0")
  fail("Relocating the installed package failed:\n${output}\n${errors}")
endif()

file(COPY "${SOURCE}/tests/native-cartridge.c" DESTINATION "${consumer}")
file(WRITE "${consumer}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.20)
project(InstalledAweBirdCartridge LANGUAGES C)
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED YES)
set(CMAKE_C_EXTENSIONS NO)
find_package(awebird-libfuturo CONFIG REQUIRED PATHS "${AWB_PACKAGE}" NO_DEFAULT_PATH)
add_executable(native-cartridge native-cartridge.c)
target_link_libraries(native-cartridge PRIVATE awebird::libfuturo)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/executable-$<CONFIG>.txt"
  CONTENT "$<TARGET_FILE:native-cartridge>")
]=])

execute_process(
  COMMAND "${CMAKE_COMMAND}" -S "${consumer}" -B "${work}/build"
    "-DCMAKE_C_COMPILER=${CC}"
    "-DAWB_PACKAGE=${prefix}/${PACKAGE_DIR}"
    "-DCMAKE_BUILD_TYPE=${CONFIG}"
  RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT "${status}" STREQUAL "0")
  fail("Installed consumer configuration failed:\n${output}\n${errors}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${work}/build" --config "${CONFIG}"
  RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT "${status}" STREQUAL "0")
  fail("Installed consumer build failed:\n${output}\n${errors}")
endif()

set(executable_file "${work}/build/executable-${CONFIG}.txt")
if(NOT EXISTS "${executable_file}")
  fail("Consumer build did not generate an executable path for configuration '${CONFIG}'")
endif()
file(READ "${executable_file}" executable)
string(STRIP "${executable}" executable)
if(NOT EXISTS "${executable}")
  fail("Installed consumer executable was not created at '${executable}'")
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
