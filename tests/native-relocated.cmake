set(work "${BUILD}/native-relocation")
set(stage "${work}/stage")
set(prefix "${work}/relocated")
set(consumer "${work}/consumer")
# These directories are private to this check under the caller's build tree.
file(REMOVE_RECURSE "${work}")
file(MAKE_DIRECTORY "${consumer}")
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${BUILD}" --prefix "${stage}" --config "${CONFIG}"
  COMMAND_ERROR_IS_FATAL ANY)
file(RENAME "${stage}" "${prefix}")
file(COPY "${SOURCE}/tests/native-diagnostic.c" "${SOURCE}/tests/diagnostic-oracle.h"
  DESTINATION "${consumer}")
file(WRITE "${consumer}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.20)
project(InstalledAweBird LANGUAGES C)
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_EXTENSIONS NO)
find_package(awebird-libfuturo CONFIG REQUIRED PATHS "${AWB_PACKAGE}" NO_DEFAULT_PATH)
add_executable(consumer native-diagnostic.c)
target_link_libraries(consumer PRIVATE awebird::libfuturo)
enable_testing()
add_test(NAME installed COMMAND consumer "${LANDSCAPE}" "${PORTRAIT}")
]=])
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${consumer}" -B "${work}/build"
  "-DCMAKE_C_COMPILER=${CC}" "-DAWB_PACKAGE=${prefix}/${PACKAGE_DIR}"
  "-DLANDSCAPE=${LANDSCAPE}" "-DPORTRAIT=${PORTRAIT}"
  COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${work}/build" --config "${CONFIG}"
  COMMAND_ERROR_IS_FATAL ANY)
# Use CTest for the installed executable's path across single- and multi-config builds.
execute_process(COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${work}/build" -C "${CONFIG}" --verbose
  OUTPUT_VARIABLE installed_result ERROR_VARIABLE installed_errors RESULT_VARIABLE status)
if(NOT status EQUAL 0)
  message(FATAL_ERROR "${installed_result}\n${installed_errors}")
endif()
execute_process(COMMAND "${SOURCE_CONSUMER}" "${LANDSCAPE}" "${PORTRAIT}"
  OUTPUT_VARIABLE source_result COMMAND_ERROR_IS_FATAL ANY)
string(REPLACE "\n" ";" lines "${source_result}")
foreach(line IN LISTS lines)
  if(NOT line STREQUAL "")
    string(FIND "${installed_result}" "${line}" matched)
    if(matched EQUAL -1)
      message(FATAL_ERROR "Installed consumer did not report '${line}':\n${installed_result}")
    endif()
  endif()
endforeach()
message(STATUS "${source_result}")
file(REMOVE_RECURSE "${work}")
