cmake_minimum_required(VERSION 3.20)
project(AweBirdTrace LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED YES)
set(CMAKE_C_EXTENSIONS NO)
set(core "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(BUILD_TESTING OFF)
add_subdirectory("${core}" core EXCLUDE_FROM_ALL)

function(trace_driver target)
  add_executable(${target} sample.c)
  target_link_libraries(${target} PRIVATE awebird)
  awb_warnings(${target})
endfunction()

trace_driver(awebird-sample)
option(AWB_BUILD_TRACE "Build the private-use instrumented diagnostic" OFF)
if(AWB_BUILD_TRACE)
  function(wrap_core_source target source)
    add_library(${target} OBJECT "${core}/src/${source}.c")
    target_include_directories(${target} PRIVATE "${core}/include")
    target_compile_definitions(${target} PRIVATE ${ARGN})
    awb_warnings(${target})
  endfunction()
  wrap_core_source(trace_bus bus awb_in=awb_in_real awb_out=awb_out_real
    awb_read=awb_read_real awb_write=awb_write_real)
  wrap_core_source(trace_cpu cpu awb_cpu_step=awb_cpu_step_real)
  wrap_core_source(trace_trap cpu_trap awb_cpu_take_pending=awb_cpu_take_pending_real)

  add_library(trace_observers OBJECT trace.c audio.c "${core}/libretro/sha256.c")
  target_include_directories(trace_observers PRIVATE
    "${core}/src" "${core}/include" "${core}/libretro")
  awb_warnings(trace_observers)

  trace_driver(awebird-trace)
  target_compile_definitions(awebird-trace PRIVATE AWB_TRACE)
  target_link_libraries(awebird-trace PRIVATE trace_observers trace_bus trace_cpu trace_trap)

  enable_testing()
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  foreach(mode IN ITEMS plain traced)
    add_executable(trace-state-${mode} state.c)
    target_include_directories(trace-state-${mode} PRIVATE "${core}/src")
    target_link_libraries(trace-state-${mode} PRIVATE awebird)
    awb_warnings(trace-state-${mode})
  endforeach()
  target_compile_definitions(trace-state-traced PRIVATE AWB_TRACE)
  target_link_libraries(trace-state-traced PRIVATE trace_observers trace_bus trace_cpu trace_trap)
  add_test(NAME trace_selftest COMMAND Python3::Interpreter -B
    "${CMAKE_CURRENT_SOURCE_DIR}/selftest.py" $<TARGET_FILE:awebird-sample>
    $<TARGET_FILE:awebird-trace> $<TARGET_FILE:trace-state-plain>
    $<TARGET_FILE:trace-state-traced>)
endif()
