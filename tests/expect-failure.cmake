# cmake -DPATTERN=<regex> -P expect-failure.cmake -- <command> [args...]
# Passes only when the command exits with status 1 and stderr matches PATTERN.
# A crash or any other exit status is reported as the wrong reason on purpose.
# The command is a CMake list, so an argument may not be empty or contain ";".
# Such an argument is rejected instead of being split or dropped.
cmake_minimum_required(VERSION 3.20)

set(command)
set(after_separator FALSE)
math(EXPR last "${CMAKE_ARGC} - 1")
foreach(index RANGE ${last})
  if(after_separator)
    if("${CMAKE_ARGV${index}}" STREQUAL "" OR "${CMAKE_ARGV${index}}" MATCHES ";")
      message(FATAL_ERROR "expect-failure arguments may not be empty or contain a semicolon")
    endif()
    list(APPEND command "${CMAKE_ARGV${index}}")
  elseif("${CMAKE_ARGV${index}}" STREQUAL "--")
    set(after_separator TRUE)
  endif()
endforeach()
if("${command}" STREQUAL "" OR "${PATTERN}" STREQUAL "")
  message(FATAL_ERROR "expect-failure needs -DPATTERN=<regex> and a command after --")
endif()

execute_process(COMMAND ${command} RESULT_VARIABLE result ERROR_VARIABLE error)
if(NOT "${result}" STREQUAL "1" OR NOT "${error}" MATCHES "${PATTERN}")
  message(FATAL_ERROR "Command failed for the wrong reason (exit ${result}): ${error}")
endif()
message(STATUS "Rejected as expected: ${PATTERN}")
