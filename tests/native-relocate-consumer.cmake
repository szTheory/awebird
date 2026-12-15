set(work "${BUILD}/${CONSUMER}-relocation")
set(stage "${work}/stage")
set(prefix "${work}/relocated")
set(consumer "${work}/consumer")

function(fail message)
  file(REMOVE_RECURSE "${work}")
  message(FATAL_ERROR "${message}")
endfunction()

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

file(COPY "${SOURCE}/tests/${CONSUMER}.c" DESTINATION "${consumer}")
file(WRITE "${consumer}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.20)
project(InstalledAweBirdConsumer LANGUAGES C)
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED YES)
set(CMAKE_C_EXTENSIONS NO)
find_package(awebird-libfuturo CONFIG REQUIRED PATHS "${AWB_PACKAGE}" NO_DEFAULT_PATH)
add_executable(consumer "${AWB_CONSUMER}.c")
target_link_libraries(consumer PRIVATE awebird::libfuturo)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/executable-$<CONFIG>.txt"
  CONTENT "$<TARGET_FILE:consumer>")
]=])

execute_process(
  COMMAND "${CMAKE_COMMAND}" -S "${consumer}" -B "${work}/build"
    "-DCMAKE_C_COMPILER=${CC}"
    "-DAWB_PACKAGE=${prefix}/${PACKAGE_DIR}" "-DAWB_CONSUMER=${CONSUMER}"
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
