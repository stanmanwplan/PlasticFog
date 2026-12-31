#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Runs one case of a concurrency test with pf_TestForkFailure preloaded (the first fork fails) and requires exit 1,
# the case's FAIL line for the worker that never started, and exactly one FAIL line.
#   cmake -Dpf_library=<preload> -Dpf_program=<test> -Dpf_case=<case> -Dpf_marker=<FAIL line> -P pf_TestForkFailure.cmake

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env "LD_PRELOAD=${pf_library}"
          "${pf_program}" "${pf_case}"
  RESULT_VARIABLE pf_status
  OUTPUT_VARIABLE pf_output
  ERROR_VARIABLE pf_error
  TIMEOUT 60)
if(NOT "${pf_status}" STREQUAL "1")
  message(FATAL_ERROR "Expected exit 1, received ${pf_status}: ${pf_output}${pf_error}")
endif()
if(NOT "${pf_output}" MATCHES "${pf_marker}")
  message(FATAL_ERROR "The child-observation assertion did not reject the missing worker: ${pf_output}${pf_error}")
endif()
string(REGEX MATCHALL "(^|\n)FAIL  [^\n]*" pf_failures "${pf_output}")
list(LENGTH pf_failures pf_failureCount)
if(NOT pf_failureCount EQUAL 1)
  message(FATAL_ERROR "Expected one failed assertion, received ${pf_failureCount}: ${pf_output}${pf_error}")
endif()
message(STATUS "The missing child was rejected")
