cmake_minimum_required(VERSION 3.20)
project(AweBird LANGUAGES C)

include(CTest)
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED YES)
set(CMAKE_C_EXTENSIONS NO)

function(awb_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /WX)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
endfunction()

set(machine_sources
  src/machine.c src/cartridge.c src/bus.c src/cpu.c src/display.c src/audio.c)
function(awb_machine_library target)
  add_library(${target} STATIC ${machine_sources})
  target_include_directories(${target} PUBLIC "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>")
  awb_warnings(${target})
endfunction()
awb_machine_library(awebird)

if(BUILD_TESTING)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(landscape "${CMAKE_CURRENT_BINARY_DIR}/awebird-landscape.ws")
  set(portrait "${CMAKE_CURRENT_BINARY_DIR}/awebird-portrait.ws")
  add_custom_command(OUTPUT "${landscape}" "${portrait}"
    COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/generate-diagnostic.py" "${landscape}"
    COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/generate-diagnostic.py" "${portrait}" --portrait
    DEPENDS tools/generate-diagnostic.py VERBATIM)
  add_custom_target(diagnostic_cartridges ALL DEPENDS "${landscape}" "${portrait}")

  add_executable(awebird-diagnostic tests/diagnostic.c)
  target_link_libraries(awebird-diagnostic PRIVATE awebird)
  add_dependencies(awebird-diagnostic diagnostic_cartridges)
  awb_warnings(awebird-diagnostic)
  add_test(NAME diagnostic COMMAND awebird-diagnostic "${landscape}" "${portrait}")

  add_executable(awebird-firmware-overlay tests/firmware-overlay.c)
  target_link_libraries(awebird-firmware-overlay PRIVATE awebird)
  add_dependencies(awebird-firmware-overlay diagnostic_cartridges)
  awb_warnings(awebird-firmware-overlay)
  add_test(NAME generated_firmware_overlay COMMAND awebird-firmware-overlay "${landscape}")

  awb_machine_library(awebird_wrong_line)
  target_compile_definitions(awebird_wrong_line PRIVATE AWB_TEST_DELAY_LINE_IRQ)
  add_executable(awebird-wrong-line tests/diagnostic.c)
  target_link_libraries(awebird-wrong-line PRIVATE awebird_wrong_line)
  add_dependencies(awebird-wrong-line diagnostic_cartridges)
  awb_warnings(awebird-wrong-line)
  add_test(NAME wrong_line_rejected COMMAND "${CMAKE_COMMAND}"
    "-DRUNNER=$<TARGET_FILE:awebird-wrong-line>" "-DLANDSCAPE=${landscape}" "-DPORTRAIT=${portrait}"
    -P "${PROJECT_SOURCE_DIR}/tests/expect-wrong-line.cmake")
endif()

option(AWB_ENABLE_LIBFUTURO "Build the pinned libfuturo diagnostic profile and package" OFF)
if(AWB_ENABLE_LIBFUTURO)
  include(cmake/NativeProfile.cmake)
endif()
