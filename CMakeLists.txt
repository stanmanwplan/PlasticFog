#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************

cmake_minimum_required(VERSION 3.16)

project(pfMessenger LANGUAGES C CXX)

find_package(Threads REQUIRED)

#---------------------------------------------------------------------------
# THE BUILD STAMP -- the short commit, nothing else.
#
# pf_BuildStamp.h is generated into the build directory from pf_BuildStamp.h.in
# with PF_BUILD_STAMP = the first seven characters of `git rev-parse HEAD`
# (`unknown` in a tree with no git, an export). It carries no time and no host name, so an unchanged tree
# builds with `ninja: no work to do.` and two hosts that built one commit print
# one stamp. It stays fresh without a manual `cmake`: the git files that change
# at a commit or a checkout -- HEAD, logs/HEAD, the checked-out ref's loose file
# where it exists, packed-refs where it exists -- are configure dependencies,
# so the first `cmake --build` after a commit reconfigures by itself, and
# configure_file rewrites the header only when the commit changed (as a
# scratch clone shows). Every main answers
# `--version` with `<name> <commit>` from it.
#---------------------------------------------------------------------------
set(PF_BUILD_STAMP "unknown")
# ONE LENGTH: the first seven characters of the full hash. `rev-parse --short`
# abbreviates to whatever a clone needs to stay unambiguous, so two clones of
# one commit could print 8a287be and 8a287be1 and be refused as two builds.
execute_process(
  COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse HEAD
  OUTPUT_VARIABLE pf_stamp_full
  RESULT_VARIABLE pf_stamp_rc
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_QUIET)
string(LENGTH "${pf_stamp_full}" pf_stamp_full_length)
if(pf_stamp_rc EQUAL 0 AND pf_stamp_full_length GREATER_EQUAL 7)
  string(SUBSTRING "${pf_stamp_full}" 0 7 pf_stamp_commit)
  set(PF_BUILD_STAMP "${pf_stamp_commit}")
  # The files whose change means a new HEAD. Each resolved through git itself,
  # so a worktree (whose .git is a file naming the main checkout's worktrees/
  # directory) and a plain checkout both name the right ones.
  execute_process(
    COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" symbolic-ref -q HEAD
    OUTPUT_VARIABLE pf_stamp_ref
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
  set(pf_stamp_paths HEAD logs/HEAD packed-refs)
  if(NOT pf_stamp_ref STREQUAL "")
    list(APPEND pf_stamp_paths "${pf_stamp_ref}")
  endif()
  foreach(pf_stamp_path IN LISTS pf_stamp_paths)
    execute_process(
      COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse --git-path "${pf_stamp_path}"
      OUTPUT_VARIABLE pf_stamp_file
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET)
    if(NOT pf_stamp_file STREQUAL "")
      get_filename_component(pf_stamp_file "${pf_stamp_file}" ABSOLUTE
                             BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
      if(EXISTS "${pf_stamp_file}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${pf_stamp_file}")
      endif()
    endif()
  endforeach()
endif()
message(STATUS "PF_BUILD_STAMP ${PF_BUILD_STAMP}")
configure_file(
  ${CMAKE_CURRENT_SOURCE_DIR}/pf_BuildStamp.h.in
  ${CMAKE_CURRENT_BINARY_DIR}/pf_BuildStamp.h
  @ONLY)
# Every target of this directory can include the generated header.
include_directories(${CMAKE_CURRENT_BINARY_DIR})

# The tree's own warning policy.  Directory scope, so every target in
# this file and every configure (presets, sanitizers, the plain build-batch
# configure) sees the same flags; CMAKE_CXX_FLAGS stays the presets' business.
# CXX only: the pinned Zimpl vendor C files must not see these flags; the
# tree's own five C files are clean without them.
set(PF_WARNING_FLAGS
  -Wall -Wextra
  -Werror=return-type -Werror=uninitialized -Werror=implicit-fallthrough
  -Werror=switch -Werror=reorder -Werror=delete-non-virtual-dtor)
foreach(pf_warning_flag IN LISTS PF_WARNING_FLAGS)
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:${pf_warning_flag}>")
endforeach()

# THE NARRATION SWITCH. Debug_Output is a compile definition for
# every target of this directory, the vendored and generated sources included:
# 0 with PF_DEBUG_OUTPUT OFF (the default -- the shipped build/ and the tested
# build-tests/ alike), 1 with -DPF_DEBUG_OUTPUT=ON (the narrated build, whose
# `#if Debug_Output >= 1` regions print). Directory scope and before the first
# target, like the warning flags above; pf_Globals.h's own value is only a default.
option(PF_DEBUG_OUTPUT "Compile the Debug_Output narration in (Debug_Output=1)" OFF)
if(PF_DEBUG_OUTPUT)
  add_compile_definitions(Debug_Output=1)
else()
  add_compile_definitions(Debug_Output=0)
endif()
message(STATUS "PF_DEBUG_OUTPUT ${PF_DEBUG_OUTPUT}")

# Transport-neutral generalized problem-input API.  This library intentionally
# has no OpenDDS, COIN-OR, or SQLite dependency so it can also be used by LLM
# tooling, local API handlers, and future applications that operate in memory.
add_library(pf_problem_input STATIC
  pf_Chaos.cpp
  pf_Hash.cpp
  pf_Json.cpp
  pf_ProblemInput.cpp
  pf_ProblemInput_Manager.cpp
)
target_compile_features(pf_problem_input PUBLIC cxx_std_17)
target_include_directories(pf_problem_input PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(pf_problem_input PUBLIC Threads::Threads)

# Keep the machine-readable contract beside the build products for app/tooling
# integration and validation outside C++.
configure_file(
  ${CMAKE_CURRENT_SOURCE_DIR}/pf_problem_input.schema.json
  ${CMAKE_CURRENT_BINARY_DIR}/pf_problem_input.schema.json
  COPYONLY
)

# The machine-readable contract for the Registration Service's structured "Q"
# query.  pf_RegistryQueryHandler::parseQuery() is the enforcement point; this
# file is what external clients and tooling validate against, and the two are
# held together by a test that feeds the schema's embedded example to the
# handler.
configure_file(
  ${CMAKE_CURRENT_SOURCE_DIR}/pf_service_query.schema.json
  ${CMAKE_CURRENT_BINARY_DIR}/pf_service_query.schema.json
  COPYONLY
)

option(PF_BUILD_PROBLEM_INPUT_TESTS "Build DDS-free problem-input tests" OFF)
if(PF_BUILD_PROBLEM_INPUT_TESTS)
  enable_testing()

  add_executable(pf_ProblemInputTests pf_ProblemInput_Tests.cpp)
  target_compile_features(pf_ProblemInputTests PRIVATE cxx_std_17)
  target_link_libraries(pf_ProblemInputTests PRIVATE pf_problem_input)
  target_compile_definitions(
    pf_ProblemInputTests
    PRIVATE PF_PROBLEM_INPUT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  )

  add_executable(
    pf_ProblemInputAdversarialTests
    pf_ProblemInput_Adversarial_Tests.cpp
  )
  target_compile_features(pf_ProblemInputAdversarialTests PRIVATE cxx_std_17)
  target_link_libraries(pf_ProblemInputAdversarialTests PRIVATE pf_problem_input)
  target_compile_definitions(
    pf_ProblemInputAdversarialTests
    PRIVATE
      PF_PROBLEM_INPUT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  )

  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9)
    target_link_libraries(pf_ProblemInputTests PRIVATE stdc++fs)
    target_link_libraries(pf_ProblemInputAdversarialTests PRIVATE stdc++fs)
  endif()
  # The results envelope is DDS-free, so it is unit-testable in this
  # configure alongside the schema layer.
  add_executable(pf_ResultsTypesTests pf_Results_Types_Tests.cpp pf_Results_Types.cpp)
  target_compile_features(pf_ResultsTypesTests PRIVATE cxx_std_17)
  target_link_libraries(pf_ResultsTypesTests PRIVATE pf_problem_input)

  add_test(NAME pf_problem_input COMMAND pf_ProblemInputTests)
  add_test(NAME pf_results_types COMMAND pf_ResultsTypesTests)
  add_test(NAME pf_problem_input_adversarial COMMAND pf_ProblemInputAdversarialTests)

  # Rules of the manager's commits, each a named test on the manager itself.
  add_executable(pf_InputRules_Tests tests/unit/pf_InputRules_Tests.cpp)
  target_compile_features(pf_InputRules_Tests PRIVATE cxx_std_17)
  target_link_libraries(pf_InputRules_Tests PRIVATE pf_problem_input)
  target_compile_definitions(
    pf_InputRules_Tests
    PRIVATE PF_PROBLEM_INPUT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9)
    target_link_libraries(pf_InputRules_Tests PRIVATE stdc++fs)
  endif()
  add_test(NAME pf_ResourceMetadataAloneDoesNotInterrupt COMMAND pf_InputRules_Tests metadata_interrupt)
  add_test(NAME pf_ReplacementKeepsReplayWindow COMMAND pf_InputRules_Tests replay_window)
  add_test(NAME pf_UpdateReadsNamesAtTheirPlace COMMAND pf_InputRules_Tests metadata_names)
  set_tests_properties(pf_UpdateReadsNamesAtTheirPlace PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_MergePatchDropsTheNullsOfANewMember COMMAND pf_InputRules_Tests merge_nulls)
  set_tests_properties(pf_MergePatchDropsTheNullsOfANewMember PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_CanonicalCatalogKeepsAnOmittedId COMMAND pf_InputRules_Tests catalog_id_absent)
  set_tests_properties(pf_CanonicalCatalogKeepsAnOmittedId PROPERTIES LABELS "unit;fast;public")
endif()

# The runtime-topology summary is part of the DDS-free problem-input layer: the
# update rules that consume a summary live in pf_ProblemInput_Manager, so the
# type must link into the same library.
#
# PLACEMENT NOTE. PF_PROBLEM_INPUT_ONLY returns at the marker below, so a block
# after that return would be invisible to the DDS-free configure -- the very
# configure whose green ctest asserts that the layer has no OpenDDS
# dependency. The block therefore sits immediately before the early return.
target_sources(pf_problem_input PRIVATE pf_RuntimeTopology.cpp)

# The resource-directed payload pair (ruling D9).  pf_ResourceEnvelope_Types
# is DDS-free for the same reason pf_Results_Types is -- it is decoded inside a
# listener callback on both the master and the subproblem paths -- so it is
# unit-testable in the DDS-free configure alongside the schema layer, and is
# built here rather than only into the service targets.
if(PF_BUILD_PROBLEM_INPUT_TESTS)
  add_executable(pf_ResourceEnvelopeTypesTests
    tests/unit/pf_ResourceEnvelope_Types_Tests.cpp
    pf_ResourceEnvelope_Types.cpp
  )
  target_compile_features(pf_ResourceEnvelopeTypesTests PRIVATE cxx_std_17)
  target_include_directories(pf_ResourceEnvelopeTypesTests
                             PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_ResourceEnvelopeTypesTests PRIVATE pf_problem_input)
  add_test(NAME pf_resource_envelope_types COMMAND pf_ResourceEnvelopeTypesTests)
endif()

configure_file(
  ${CMAKE_CURRENT_SOURCE_DIR}/pf_runtime_topology.schema.json
  ${CMAKE_CURRENT_BINARY_DIR}/pf_runtime_topology.schema.json
  COPYONLY
)

# The Workbench and Engines refusal-inventory targets.
#
# Both live HERE rather than in the end-of-file block for the reason the
# PLACEMENT NOTE above records: PF_PROBLEM_INPUT_ONLY returns before
# the end of this file, so a target registered after that return is invisible
# to the DDS-free configure.
#
# They belong in the DDS-free configure on their own merits too. The refusals
# these two files pin are codec-level -- pf_ProblemInput's own semantic
# validation, on the same report.error path as every other refusal it makes --
# so neither target needs pf_ProblemGraph_Builder, pf_Graph, or OpenDDS, and
# neither should pay for them. That is the whole difference between these and
# pf_RefusalInventory_Tests, which pins NOTES emitted during graph projection
# and therefore must link the full runtime.
if(PF_BUILD_PROBLEM_INPUT_TESTS)
  add_executable(
    pf_RefusalInventory_Workbench_Tests
    tests/unit/pf_RefusalInventory_Workbench_Tests.cpp
  )
  target_compile_features(pf_RefusalInventory_Workbench_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_RefusalInventory_Workbench_Tests
                             PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_RefusalInventory_Workbench_Tests PRIVATE pf_problem_input)
  add_test(NAME pf_RefusalInventory_Workbench
           COMMAND pf_RefusalInventory_Workbench_Tests)
  set_tests_properties(pf_RefusalInventory_Workbench
                       PROPERTIES LABELS "unit;fast;public")

  add_executable(
    pf_RefusalInventory_Engines_Tests
    tests/unit/pf_RefusalInventory_Engines_Tests.cpp
  )
  target_compile_features(pf_RefusalInventory_Engines_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_RefusalInventory_Engines_Tests
                             PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_RefusalInventory_Engines_Tests PRIVATE pf_problem_input)
  add_test(NAME pf_RefusalInventory_Engines
           COMMAND pf_RefusalInventory_Engines_Tests)
  set_tests_properties(pf_RefusalInventory_Engines
                       PROPERTIES LABELS "unit;fast;public")
endif()

# THE cuOpt PROBE, and why one line of it lives up here.
#
# PLACEMENT, for the same reason the blocks above record: this is BEFORE
# PF_PROBLEM_INPUT_ONLY's early return, and a link setting registered after
# that return is invisible to the DDS-free configure.
#
# WHY pf_problem_input NEEDS THIS AT ALL. pf_ProblemInput's executability
# predicate is PROBE-CONDITIONAL for cuopt -- it answers
# "can this machine run cuopt at this moment", not "is cuopt compiled in" -- and
# the probe is a dlopen/dlsym of a library that is not linked and need not
# exist. pf_CuOptProbe.h is header-only precisely so this stays a LINK setting
# and not a source dependency: no COIN-OR, no HiGHS, no engine layer enters the
# codec library, which keeps pf_problem_input the dependency-free thing it is.
#
# THE ALTERNATIVES ARE WORSE. Linking the engine layer into the codec would drag COIN-OR into
# pf_ProblemInputTests, pf_catalog and pf_conductor_api to answer a dlopen
# question. Dependency-injecting the probe from the engine layer would leave
# pf_App -- which links pf_problem_input and NOT the engine layer, and which is
# where submit actually refuses -- with no one to inject it, so it would answer
# "unavailable" forever while the lanes reported success.
#
# On glibc 2.34+ CMAKE_DL_LIBS resolves to a stub libdl and dlopen lives in
# libc, so this is free on a modern host and correct on an older one.
target_link_libraries(pf_problem_input PUBLIC ${CMAKE_DL_LIBS})

# Allows schema tooling and its tests to be configured on systems that do not
# install the OpenDDS/COIN-OR runtime.  The default remains the complete build.
option(PF_PROBLEM_INPUT_ONLY "Configure only the transport-neutral problem-input library" OFF)
if(PF_PROBLEM_INPUT_ONLY)
  return()
endif()

find_package(OpenDDS REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SQLITE3 REQUIRED sqlite3)

# Registration Service schema and structured-query tests.  Default OFF so the
# ordinary build of the five service executables is unaffected.
#
# These need OPENDDS_TARGET_SOURCES even though nothing in them speaks DDS:
# pf_ServicesRepo.h includes pf_Service.h, which pulls in OpenDDS/ACE and the
# generated Messenger types.  That is a property of the tree, not a workaround.
option(PF_BUILD_REGDB_TESTS "Build Registration Service schema tests" OFF)

# Explicit dependency root for COIN-OR / DIP.
# Configure with either of:
#   export COIN_OR_INSTALL_DIR=/path/to/coin-or        (preferred)
#   cmake -S . -B build -G Ninja -DCOIN_OR_ROOT=/path/to/coin-or
#
# The environment variable is the default so that no absolute path to one
# developer's machine has to live in the tree; an explicit -DCOIN_OR_ROOT
# still wins over it.
set(COIN_OR_ROOT "$ENV{COIN_OR_INSTALL_DIR}" CACHE PATH "Root of COIN-OR/DIP installation")

set(COIN_OR_INCLUDE_DIR "${COIN_OR_ROOT}/include")
set(COIN_OR_LIB_DIR     "${COIN_OR_ROOT}/lib")

if(NOT COIN_OR_ROOT)
  message(WARNING "COIN_OR_ROOT is not set and COIN_OR_INSTALL_DIR is not exported. "
                  "Targets that need DIP/COIN-OR may fail to configure or link.")
endif()

set(opendds_libs
  OpenDDS::Dcps
  OpenDDS::InfoRepoDiscovery
  OpenDDS::Tcp
  OpenDDS::Rtps
  OpenDDS::Rtps_Udp
)

set(coinor_rmp_libs
  ${COIN_OR_LIB_DIR}/libDecomp.so
  # the solver interface itself: the cut layer reads an engine's type to give its solves the request's limit
  ${COIN_OR_LIB_DIR}/libOsi.so
  ${COIN_OR_LIB_DIR}/libOsiSym.so
  ${COIN_OR_LIB_DIR}/libCbc.so
  ${COIN_OR_LIB_DIR}/libAlps.so
  ${COIN_OR_LIB_DIR}/libCoinUtils.so
  ${COIN_OR_LIB_DIR}/libCbcSolver.so
  ${COIN_OR_LIB_DIR}/libOsiCbc.so
)

set(coinor_sub_libs
  ${COIN_OR_LIB_DIR}/libOsiSym.so
)

function(pf_common_target_setup target_name)
  target_compile_features(${target_name} PRIVATE cxx_std_17)

  target_include_directories(${target_name}
    PUBLIC
      ${SQLITE3_INCLUDE_DIRS}
      ${COIN_OR_INCLUDE_DIR}
  )

  target_link_directories(${target_name}
    PRIVATE
      ${SQLITE3_LIBRARY_DIRS}
      ${COIN_OR_LIB_DIR}
  )

  target_link_libraries(${target_name}
    PRIVATE
      ${opendds_libs}
      ${SQLITE3_LIBRARIES}
  )

  if(SQLITE3_CFLAGS_OTHER)
    target_compile_options(${target_name} PRIVATE ${SQLITE3_CFLAGS_OTHER})
  endif()

  if(SQLITE3_LDFLAGS_OTHER)
    target_link_options(${target_name} PRIVATE ${SQLITE3_LDFLAGS_OTHER})
  endif()
endfunction()

# pf_RmpService
add_executable(pf_RmpService
  App_Rmp_Service.cpp
  pf_Command.cpp
  pf_Commands.cpp
  pf_Commands_Writer.cpp
  pf_Constructs_Courier.cpp
  pf_SubprobSolution_Listener.cpp
  pf_SubprobSolution_Reader.cpp
  pf_DataCollection_Module.cpp
  pf_DecompApp.cpp
  pf_OracleMip.cpp
  pf_OracleMipEngine.cpp
  pf_WindowBound.cpp
  pf_OracleEngine.cpp
  pf_RootStart.cpp
  pf_EngineContract.cpp
  pf_Domain.cpp
  pf_FailurePolicy.cpp
  pf_FilteredTopic.cpp
  pf_Graph.cpp
  pf_GraphMap.cpp
  pf_Heartbeat.cpp
  pf_Participant.cpp
  pf_PhysicalNode_Module.cpp
  pf_ReducedCosts.cpp
  pf_ReducedCosts_Writer.cpp
  pf_Publisher.cpp
  pf_Results_Gateway.cpp
  pf_Results_Types.cpp
  pf_Results_Writer.cpp
  pf_ReplyTable.cpp
  pf_ServiceStatus_Writer.cpp
  pf_RmpService_Rmp_Listener.cpp
  pf_RmpService_Rmp_Reader.cpp
  pf_RmpService_Solver_Manager.cpp
  pf_Rmp_Module.cpp
  pf_DeferredCommandQueue.cpp
  pf_SolverStateMachine.cpp
  pf_Rmp_Writer.cpp
  pf_ServiceId_Manager.cpp
  pf_Subscriber.cpp
  pf_Subprob_Module.cpp
  pf_Subprob_Writer.cpp
  pf_Topic.cpp
  pf_Utilize_SubprobSolution.cpp
  pf_Utilize_Rmp.cpp
)
OPENDDS_TARGET_SOURCES(pf_RmpService Messenger.idl)
pf_common_target_setup(pf_RmpService)
target_link_libraries(pf_RmpService PRIVATE ${coinor_rmp_libs})
# The results envelope is serialized with pf_Json, which ships in this library.
target_link_libraries(pf_RmpService PRIVATE pf_problem_input)

# pf_App
add_executable(pf_App
  App.cpp
  pf_AppService_Commands_Listener.cpp
  pf_AppService_Commands_Reader.cpp
  pf_Command.cpp
  pf_Commands.cpp
  pf_Commands_Writer.cpp
  pf_DataCollection_Module.cpp
  pf_Domain.cpp
  pf_FilteredTopic.cpp
  pf_Graph.cpp
  pf_GraphMap.cpp
  pf_OverallProblem.cpp
  pf_OverallProblem_Writer.cpp
  pf_Participant.cpp
  pf_PhysicalNode_Module.cpp
  pf_ProblemGraph_Builder.cpp
  pf_Publisher.cpp
  pf_Results_Gateway.cpp
  pf_Results_Listener.cpp
  pf_Results_Reader.cpp
  pf_Results_Types.cpp
  pf_ServiceStatus_Listener.cpp
  pf_ServiceStatus_Writer.cpp
  pf_Rmp_Module.cpp
  pf_Rmp_Writer.cpp
  pf_ServiceId_Manager.cpp
  pf_Submit_Flow.cpp
  pf_Subscriber.cpp
  pf_Subprob_Module.cpp
  pf_Subprob_Writer.cpp
  pf_Topic.cpp
  pf_Utilize.cpp
)
OPENDDS_TARGET_SOURCES(pf_App Messenger.idl)
pf_common_target_setup(pf_App)
target_link_libraries(pf_App PRIVATE pf_problem_input)

# pf_RegService
add_executable(pf_RegService
  App_Register_Service.cpp
  pf_Command.cpp
  pf_Commands.cpp
  pf_Commands_Writer.cpp
  pf_Domain.cpp
  pf_FilteredTopic.cpp
  pf_Participant.cpp
  pf_Publisher.cpp
  pf_RegService_Commands_Listener.cpp
  pf_RegService_Commands_Reader.cpp
  pf_RegistryQueryHandler.cpp
  pf_Service.cpp
  pf_ServiceId_Manager.cpp
  pf_ServicesRepo.cpp
  pf_Subscriber.cpp
  pf_Topic.cpp
)
OPENDDS_TARGET_SOURCES(pf_RegService Messenger.idl)
pf_common_target_setup(pf_RegService)
# pf_RegistryQueryHandler serializes the CAPABILITIES and OPTIONS columns with
# the in-tree pf_Json codec, which lives in the transport-neutral
# pf_problem_input library.
target_link_libraries(pf_RegService PRIVATE pf_problem_input)

# pf_OvrService
add_executable(pf_OvrService
  App_OverallProblem_Service.cpp
  pf_Command.cpp
  pf_Commands.cpp
  pf_Commands_Writer.cpp
  pf_DataCollection_Module.cpp
  pf_Domain.cpp
  pf_FilteredTopic.cpp
  pf_Graph.cpp
  pf_GraphMap.cpp
  pf_Heartbeat.cpp
  pf_OverallProblem.cpp
  pf_Participant.cpp
  pf_PhysicalNode_Module.cpp
  pf_Publisher.cpp
  pf_OpService_OverallProblem_Listener.cpp
  pf_OpService_OverallProblem_Reader.cpp
  pf_ServiceStatus_Writer.cpp
  pf_Rmp_Module.cpp
  pf_Rmp_Writer.cpp
  pf_ServiceId_Manager.cpp
  pf_Subscriber.cpp
  pf_Subprob_Module.cpp
  pf_Subprob_Writer.cpp
  pf_Topic.cpp
)
OPENDDS_TARGET_SOURCES(pf_OvrService Messenger.idl)
target_compile_features(pf_OvrService PRIVATE cxx_std_17)
target_link_libraries(pf_OvrService PRIVATE ${opendds_libs})
# pf_Chaos (PF_CHAOS, read once in main) ships in pf_problem_input.
target_link_libraries(pf_OvrService PRIVATE pf_problem_input)

# pf_SubService
add_executable(pf_SubService
  App_Subprob_Service.cpp
  pf_Command.cpp
  pf_Commands.cpp
  pf_Commands_Writer.cpp
  pf_Constructs_Courier.cpp
  pf_SubprobSolution.cpp
  pf_SubprobSolution_Writer.cpp
  pf_DataCollection_Module.cpp
  pf_Domain.cpp
  pf_FilteredTopic.cpp
  pf_Graph.cpp
  pf_GraphMap.cpp
  pf_Heartbeat.cpp
  pf_OverallProblem.cpp
  pf_Participant.cpp
  pf_PhysicalNode_Module.cpp
  pf_ReducedCosts.cpp
  pf_ReducedCosts_Listener.cpp
  pf_ReducedCosts_Reader.cpp
  pf_Publisher.cpp
  pf_Results_Gateway.cpp pf_Results_Types.cpp
  pf_Rmp_Module.cpp
  pf_Subscriber.cpp
  pf_SubprobService_Solver_Manager.cpp
  pf_SubprobService_Subprob_Listener.cpp
  pf_DeferredCommandQueue.cpp
  pf_SolverStateMachine.cpp
  pf_SubprobEventQueue.cpp
  pf_SubprobService_Subprob_Reader.cpp
  pf_ServiceStatus_Writer.cpp
  pf_FailurePolicy.cpp
  pf_ServiceId_Manager.cpp
  pf_Subprob_Module.cpp
  pf_Topic.cpp
  pf_Utilize_ReducedCosts.cpp
  pf_Utilize_Subprob.cpp
)
OPENDDS_TARGET_SOURCES(pf_SubService Messenger.idl)
pf_common_target_setup(pf_SubService)
target_link_libraries(pf_SubService PRIVATE ${coinor_sub_libs})

#-----------------------------------------------------------------------------
# Track A -- legacy unit tests.
#
# Off by default: a default configure must produce byte-identical service
# binaries. Enable with -DPF_BUILD_UNIT_TESTS=ON and run via CTest:
#   ctest --test-dir build -R pf_ --output-on-failure
#
# Labels follow the KB CTest label standard (RFF Test Suite Strategy, its label section).
#-----------------------------------------------------------------------------
option(PF_BUILD_UNIT_TESTS "Build PlasticFog legacy unit tests" OFF)
if(PF_BUILD_UNIT_TESTS)
  enable_testing()

  set(PF_TEST_FIXTURE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")

  # pf_ServiceId_Manager needs only the standard library.
  add_executable(pf_ServiceIdManager_Tests
    tests/unit/pf_ServiceIdManager_Tests.cpp
    pf_ServiceId_Manager.cpp
  )
  target_compile_features(pf_ServiceIdManager_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ServiceIdManager_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

  # The solver state machine and its deferred-command queue depend on
  # pf_Globals.h, pf_Error.h and the standard library only -- no OpenDDS, no
  # COIN-OR -- which is what makes the CSV-driven table test cheap to run.
  # The failure-policy model depends on pf_Error.h and the standard library
  # only, like the state machine above, so its table test is cheap enough to
  # run on every configure.
  add_executable(pf_FailurePolicy_Tests
    tests/unit/pf_FailurePolicy_Tests.cpp
    pf_FailurePolicy.cpp
  )
  target_compile_features(pf_FailurePolicy_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_FailurePolicy_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

  add_executable(pf_SolverStateMachine_Tests
    tests/unit/pf_SolverStateMachine_Tests.cpp
    pf_DeferredCommandQueue.cpp
    pf_SolverStateMachine.cpp
  )
  target_compile_features(pf_SolverStateMachine_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_SolverStateMachine_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_definitions(pf_SolverStateMachine_Tests
    PRIVATE PF_TEST_FIXTURE_DIR="${PF_TEST_FIXTURE_DIR}")


  # pf_Graph.h transitively includes the module headers, which pull in full
  # OpenDDS/ACE and the generated Messenger types, so this target needs the
  # complete toolchain. The source list below is the minimal closure that
  # links; it is derived from the linker, not guessed.
  add_executable(pf_Graph_Tests
    tests/unit/pf_Graph_Tests.cpp
    pf_Graph.cpp
    pf_GraphMap.cpp
    pf_Command.cpp
    pf_Commands.cpp
    pf_DataCollection_Module.cpp
    pf_PhysicalNode_Module.cpp
    pf_Rmp_Module.cpp
    pf_Subprob_Module.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_Graph_Tests Messenger.idl)
  pf_common_target_setup(pf_Graph_Tests)
  target_include_directories(pf_Graph_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_definitions(pf_Graph_Tests
    PRIVATE PF_TEST_FIXTURE_DIR="${PF_TEST_FIXTURE_DIR}")


  # Rules of the modules a service receives (their data collections), each a
  # named test; the same toolchain and module sources as pf_Graph_Tests.
  add_executable(pf_ModuleRules_Tests
    tests/unit/pf_ModuleRules_Tests.cpp
    pf_Command.cpp
    pf_Commands.cpp
    pf_DataCollection_Module.cpp
    pf_Rmp_Module.cpp
    pf_Subprob_Module.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_ModuleRules_Tests Messenger.idl)
  pf_common_target_setup(pf_ModuleRules_Tests)
  target_include_directories(pf_ModuleRules_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

  # pf_Commands.h includes the generated Messenger type support and full
  # OpenDDS/ACE, so this target needs the same toolchain as pf_Graph_Tests.
  # The source list is the minimal closure: the model of ownership under test
  # lives entirely in pf_Command.cpp and pf_Commands.cpp.
  add_executable(pf_Commands_Tests
    tests/unit/pf_Commands_Tests.cpp
    pf_Command.cpp
    pf_Commands.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_Commands_Tests Messenger.idl)
  pf_common_target_setup(pf_Commands_Tests)
  target_include_directories(pf_Commands_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})


  # The price wire's value field. No packer or listener seam
  # runs without DDS, so this drives the generated struct and the generated
  # serializer the writers and listeners hand their samples to.
  add_executable(pf_WireValue_Tests
    tests/unit/pf_WireValue_Tests.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_WireValue_Tests Messenger.idl)
  pf_common_target_setup(pf_WireValue_Tests)
  target_include_directories(pf_WireValue_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  # Registered: realValue is a double and integerValue 64 bits.
  add_test(NAME pf_WireValue COMMAND pf_WireValue_Tests)
  set_tests_properties(pf_WireValue PROPERTIES LABELS "unit;fast;public")


  # Role-aware verb attachment (docs/design/generalized_verb_attachment.md).
  # pf_ProblemGraph_Builder.cpp pulls in pf_Graph and the module headers, which
  # bring full OpenDDS/ACE and the generated Messenger types, so this target
  # needs the same toolchain as pf_Graph_Tests plus the schema library the
  # builder's input types live in.
  add_executable(pf_VerbAttachment_Tests
    tests/unit/pf_VerbAttachment_Tests.cpp
    pf_ProblemGraph_Builder.cpp
    pf_Graph.cpp
    pf_GraphMap.cpp
    pf_Command.cpp
    pf_Commands.cpp
    pf_DataCollection_Module.cpp
    pf_PhysicalNode_Module.cpp
    pf_Rmp_Module.cpp
    pf_Subprob_Module.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_VerbAttachment_Tests Messenger.idl)
  pf_common_target_setup(pf_VerbAttachment_Tests)
  target_include_directories(pf_VerbAttachment_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_VerbAttachment_Tests PRIVATE pf_problem_input)


  # pf_ServicesRepo.h includes pf_Service.h, which pulls in full OpenDDS/ACE
  # and the generated Messenger types, so this target needs the same treatment
  # as pf_Graph_Tests. Its add_test carries a WORKING_DIRECTORY because the
  # database path is the hardcoded relative "pf_ServicesRepo.db".
  add_executable(pf_ServicesRepo_Tests
    tests/unit/pf_ServicesRepo_Tests.cpp
    pf_ServicesRepo.cpp
    pf_RegistryQueryHandler.cpp
    pf_Service.cpp
    pf_Graph.cpp
    pf_GraphMap.cpp
    pf_Command.cpp
    pf_Commands.cpp
    pf_DataCollection_Module.cpp
    pf_PhysicalNode_Module.cpp
    pf_Rmp_Module.cpp
    pf_Subprob_Module.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_ServicesRepo_Tests Messenger.idl)
  pf_common_target_setup(pf_ServicesRepo_Tests)
  target_include_directories(pf_ServicesRepo_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_ServicesRepo_Tests PRIVATE pf_problem_input)

  # Rules of the Register service, each a named test on the repository's and
  # the service's own functions (the raw lookup, the database a Register
  # starts on, the lookup replies on their way out). The same sources as the
  # target above; each case runs in a directory of its own.
  add_executable(pf_RegisterRules_Tests
    tests/unit/pf_RegisterRules_Tests.cpp
    pf_ServicesRepo.cpp
    pf_RegistryQueryHandler.cpp
    pf_Service.cpp
    pf_Graph.cpp
    pf_GraphMap.cpp
    pf_Command.cpp
    pf_Commands.cpp
    pf_DataCollection_Module.cpp
    pf_PhysicalNode_Module.cpp
    pf_Rmp_Module.cpp
    pf_Subprob_Module.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_RegisterRules_Tests Messenger.idl)
  pf_common_target_setup(pf_RegisterRules_Tests)
  target_include_directories(pf_RegisterRules_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_RegisterRules_Tests PRIVATE pf_problem_input)
  foreach(pf_register_rule
          "pf_RawLookupCannotChangeTheRegistry=raw_lookup"
          "pf_RegisterNeedsItsOwnFreshDatabase=fresh_database"
          "pf_FailedLookupReplyIsTriedAgain=reply_retry"
          "pf_RegistryWaitsOutAReadersLock=reader_lock"
          "pf_RegistryLookupWaitsOutAWritersLock=lookup_lock")
    string(REPLACE "=" ";" pf_register_rule_pair "${pf_register_rule}")
    list(GET pf_register_rule_pair 0 pf_register_rule_name)
    list(GET pf_register_rule_pair 1 pf_register_rule_case)
    add_test(NAME ${pf_register_rule_name} COMMAND pf_RegisterRules_Tests ${pf_register_rule_case})
    set_tests_properties(${pf_register_rule_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  # Both heavy targets write into their working directory: pf_Graph writes
  # <name>.g/.gmap and pf_ServicesRepo writes the hardcoded relative
  # pf_ServicesRepo.db. Give each its own directory so a stale artifact from
  # one run cannot influence the next.
  file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/test_run/pf_Graph")
  file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/test_run/pf_ServicesRepo")

  add_test(NAME pf_ServiceIdManager COMMAND pf_ServiceIdManager_Tests)
  add_test(NAME pf_SolverStateMachine COMMAND pf_SolverStateMachine_Tests)
  add_test(NAME pf_HaltCancelsAPendingPolicyDecision COMMAND pf_SolverStateMachine_Tests halt_cancels_policy)
  add_test(NAME pf_ResultsRequestWaitsForTheCampaign COMMAND pf_SolverStateMachine_Tests results_while_running)
  add_test(NAME pf_FailurePolicy     COMMAND pf_FailurePolicy_Tests)
  add_test(NAME pf_Commands         COMMAND pf_Commands_Tests)
  add_test(NAME pf_VerbAttachment   COMMAND pf_VerbAttachment_Tests)
  add_test(NAME pf_Graph            COMMAND pf_Graph_Tests
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/test_run/pf_Graph")
  add_test(NAME pf_RemoveDataCollectionRemovesEveryMatch COMMAND pf_ModuleRules_Tests remove_collections)
  add_test(NAME pf_RetiredModuleFreesItsCollections COMMAND pf_ModuleRules_Tests retired_module)
  add_test(NAME pf_TrimmingAnEmptyCollectionReadsNothing COMMAND pf_ModuleRules_Tests trim_empty)
  add_test(NAME pf_ServicesRepo     COMMAND pf_ServicesRepo_Tests
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/test_run/pf_ServicesRepo")

  set_tests_properties(
    pf_ServiceIdManager pf_SolverStateMachine pf_FailurePolicy pf_Graph pf_ServicesRepo
    pf_Commands pf_VerbAttachment
    pf_HaltCancelsAPendingPolicyDecision pf_ResultsRequestWaitsForTheCampaign
    pf_RemoveDataCollectionRemovesEveryMatch pf_RetiredModuleFreesItsCollections
    pf_TrimmingAnEmptyCollectionReadsNothing
    PROPERTIES LABELS "unit;fast;public")

  # The end-to-end harness is registered here too: it is a plain script with no
  # build dependency, so wiring it in costs one add_test. It launches an
  # 8-process DDS constellation, so it must never run concurrently with another
  # test or with a second constellation.
  add_test(
    NAME pf_e2e_pf001
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_scenario.sh" --scenario pf001
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_pf002
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_scenario.sh" --scenario pf002
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  # These two are lanes like the rest of them and are labelled as such. The
  # comment above says this pair must never run beside a second constellation;
  # RESOURCE_LOCK is what makes that true rather than merely stated. The lock is
  # named for the DOMAIN they use -- run_scenario.sh is domain 200 / InfoRepo
  # port 12346 (run_scenario.sh's DOMAIN and INFOREPO_PORT defaults) -- so it
  # contends with exactly the tests it shares a wire with.
  set_tests_properties(pf_e2e_pf001 pf_e2e_pf002 PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_200
    TIMEOUT 900)

  # The CPU end-to-end ENGINE lanes are in the suite on exactly the same terms.
  # tests/e2e/run_engines.sh is a plain script with no build dependency; it
  # resolves its own repo root, fixtures and build directory from BASH_SOURCE
  # (run_engines.sh's REPO_ROOT and BUILD_DIR lines) and defaults to domain 260
  # and InfoRepo port 12360 (its DOMAIN and INFOREPO_PORT defaults), so a lane
  # needs no argument beyond its name and no environment ctest does not already
  # carry.
  #
  # One add_test per lane, invoked as its own --lane <name> rather than
  # --lane all, so a failure names the lane it came from. Each stands up the
  # same six-process constellation on the same domain and port as every other,
  # hence RUN_SERIAL and a RESOURCE_LOCK on that lane: two of these running at
  # once is a false failure, not a defect.
  #
  # Not in THIS list: the six real-cuOpt lanes (pfe006-farm-cuopt,
  # pfe006-debt-cuopt, pfe006-sampled-cuopt, pfe004h-cuopt, cuopt-smoke,
  # cuopt-roles-smoke), which need a GPU and a cuOpt install the machines this
  # suite runs on need not have (they are excluded from --lane all for the
  # same reason); they are
  # registered below, label `cuopt`, through tests/e2e/run_cuopt_lane.sh, and
  # are Skipped where cuOpt cannot be loaded. Not registered at all: the bhs
  # ladder (tests/tools/bhs), a 16-minute matrix with its own driver, not a lane.
  #
  # The last two, lr-remote-abort and lr-remote-substitute, are the
  # remote arms of tests/fixtures/lr/local_fail -- the first lanes that route a
  # REPORTED leaf failure. Their document is all-inline, so run_engines.sh
  # drives them through tests/e2e/run_document.sh, on the same domain and port
  # and under the same lock.
  set(PF_E2E_ENGINE_LANES
    pfe001
    pfe004h
    pfe-mixed
    pfe-cuopt-refusal
    pfe-cuopt-stub
    pfe-certify
    pfe-fallback
    pfe006-debt
    pfe006-k1
    pfe006-sampled
    pfe006-farm
    pfe006-escalate
    pfe006-rider-fail
    pfe006-rider-recover
    pfe006-rider-departed
    pfe006-rider-unsettled
    pfe006-rider-unsettled-false
    pfe006-stale-caught
    pfe006-mixed-policy
    pfe006-inline-unsettled
    lr-remote-abort
    lr-remote-substitute)
  foreach(pf_lane IN LISTS PF_E2E_ENGINE_LANES)
    add_test(
      NAME pf_e2e_${pf_lane}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_engines.sh" --lane ${pf_lane}
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(pf_e2e_${pf_lane} PROPERTIES
      LABELS "integration;distributed;public;e2e;lane"
      RUN_SERIAL TRUE
      RESOURCE_LOCK dds_lane_260
      TIMEOUT 900)
  endforeach()

  # THE REAL-cuOpt LANES, label `cuopt`. The command is
  # tests/e2e/run_cuopt_lane.sh <lane>: it asks this build's pf_App (a dry run
  # of Pf_e006_debt_cuopt from a scratch directory) whether a cuopt binding can
  # execute in this session; if it can, the lane runs with PF_E2E_CUOPT=1 (the
  # one variable it sets), and if the probe refuses, the script prints one
  # SKIP line and exits 77, which SKIP_RETURN_CODE makes ctest report as
  # Skipped -- never passed. `ctest -LE cuopt` leaves them out.
  set(PF_E2E_CUOPT_LANES
    cuopt-smoke
    cuopt-roles-smoke
    pfe006-debt-cuopt
    pfe006-farm-cuopt
    pfe006-sampled-cuopt
    pfe004h-cuopt)
  foreach(pf_lane IN LISTS PF_E2E_CUOPT_LANES)
    add_test(
      NAME pf_e2e_${pf_lane}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_cuopt_lane.sh" ${pf_lane}
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(pf_e2e_${pf_lane} PROPERTIES
      LABELS "integration;distributed;public;e2e;lane;cuopt"
      RUN_SERIAL TRUE
      RESOURCE_LOCK dds_lane_260
      TIMEOUT 900
      SKIP_RETURN_CODE 77)
  endforeach()

  # The abort lane under the chaos knob. The RMP holds its
  # terminal event back 1500 ms; the lane asserts the abort lane's own verdict
  # plus `chaos=delay_terminal_event_ms applied` and zero st_NONE refusals.
  add_test(
    NAME pf_e2e_lr-remote-abort_chaos
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_engines.sh" --lane lr-remote-abort
            --chaos rmp=delay_terminal_event_ms:1500
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_lr-remote-abort_chaos PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # The four other end-to-end consumers. A consumer runnable by hand and by
  # nothing else is untested -- a harness that nothing runs decays without
  # anyone noticing -- so they run on the engine lanes' terms: RUN_SERIAL, a
  # TIMEOUT, and a RESOURCE_LOCK.
  #
  # The locks are named per DOMAIN rather than one shared name, because the
  # domain is what the collision actually is. run_scenario.sh is domain 200 /
  # port 12346 (run_scenario.sh's defaults); run_reuse.sh and run_inline.sh are
  # BOTH domain 250 / port 12350 (the two runners' DOMAIN defaults), so those
  # two share one lock with each other and contend with nothing else; the
  # engine lanes keep dds_lane_260; and pf_e2e_address_options, further down,
  # holds dds_lane_261 on its own wire (domain 261 / port 12361). Four wires,
  # four locks.
  #
  # pf_e2e_selftest_nodist does not invoke run_scenario.sh directly. The nodist
  # gate self-test is SUPPOSED to exit non-zero, and WILL_FAIL would accept
  # ANY non-zero exit -- a broken build, a constellation that never came up, a
  # staging error -- and record it as this test passing. The wrapper asserts
  # the shape of the failure instead; see tests/tools/selftest_nodist_expect.sh.
  #
  # run_scenario.sh --inject-stale, REGISTERED and ungated. The injector's
  # writer offers the leaf's own liveliness lease -- the default infinite lease
  # never matches the RMP's SUBPROB_SOLUTION reader's 15 s request -- so it
  # matches a settled constellation at once, and the RMP rejects its sample by
  # name (transport.stale_reply naming the published ids and iteration
  # 999999). Its own wire, domain 260 / port 12360, under dds_lane_260. See
  # tests/e2e/README.md.
  add_test(
    NAME pf_e2e_pf002_inject_stale
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_scenario.sh" --scenario pf002 --inject-stale
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf002_inject_stale PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)
  # THE LYING CHILD: sub2 under
  # PF_CHAOS=lie_ready_without_reply adopts, says so, and withholds every cost
  # reply; the reply limit (transport.timeout, 20 s) names it, the lease does
  # not (it is alive), Substitute's round-skip follows, the campaign ends Feasible
  # with the block priced locally (assert_scenario.sh's degraded profile, mode
  # liar). Its own wire, domain
  # 260 / port 12360, under dds_lane_260.
  add_test(
    NAME pf_e2e_fi_lying_child
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_scenario.sh" --scenario pf002
            --degrade sub2 --degrade-mode liar --chaos sub2=lie_ready_without_reply
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_fi_lying_child PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)
  # THE POLICY BLOCK'S LEAF FAILS AT
  # THE TERMINAL ROUND: run_engines.sh --lane pfe006-k1-fail (the pfe006-debt
  # document, terminal_only on both children, K = 1, untouched) with
  # PF_CHAOS=fail_reply_at_round:7 on child A's line (sub1, 10058): its 7th
  # cost reply is reported as a solver failure by the path a real failure
  # takes; the master routes it (outcome=reported_failure_routed) and the
  # policy resolves the block, the campaign ending by name
  # (assert_pfe006_k1_fail.sh). The engines lanes' wire, domain 260 / port
  # 12360, under dds_lane_260.
  add_test(
    NAME pf_e2e_fi_k1_terminal_failure
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_engines.sh" --lane pfe006-k1-fail
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_fi_k1_terminal_failure PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)
  # THE RIDER'S REPLY DROPPED ONCE:
  # run_engines.sh --lane pfe006-rider-drop (the T1 fixture, rider_fail:
  # deadline 5.0 s, 2 retries, fail_run, untouched) with PF_CHAOS=drop_rider_reply
  # on child A's line (sub1, 10058): its first certify-rider reply is built and
  # not written, the master's deadline expires once, the rider is re-issued
  # once and answered, the claim settles and the run converges at -61 with
  # pfe006-debt's own ledger (assert_pfe006_rider_drop.sh). The engines lanes'
  # wire, domain 260 / port 12360, under dds_lane_260.
  add_test(
    NAME pf_e2e_fi_rider_drop
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_engines.sh" --lane pfe006-rider-drop
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_fi_rider_drop PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)
  # A RIDER WHOSE CANDIDATE SOLVE FAILED:
  # run_engines.sh --lane pfe006-rider-candidate (pfe006-debt's document,
  # untouched) with PF_CHAOS=fail_rider_candidate on child A's line (sub1,
  # 10058): the candidate answer of every request that carries a certify rider
  # is discarded as a failed solve. The rider forces the certification
  # whatever the candidate did, so child A's certifier answers, the master
  # routes no failure, and the run ends with pfe006-debt's own ledger
  # (assert_pfe006_rider_candidate.sh). The engines lanes' wire, domain 260 /
  # port 12360, under dds_lane_260.
  add_test(
    NAME pf_e2e_fi_rider_candidate
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_engines.sh" --lane pfe006-rider-candidate
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_fi_rider_candidate PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)
  # A STOP, AND A SPOT UPDATE, DURING
  # THE RIDER WAIT: run_engines.sh --lane pfe006-rider-stop and
  # --lane pfe006-rider-update (the T1 fixture, rider_fail, untouched; the
  # stall hook on child A for every rider reply holds the master's rider wait
  # open for three 5-second deadlines; inside that window the lane's hook
  # sends one command against the campaign's snapshot: a stop at the root, or
  # an execution-only update with interrupt never). The verdicts
  # (assert_pfe006_rider_stop.sh, assert_pfe006_rider_update.sh) pin what the
  # runs showed. The engines lanes' wire, domain 260 / port 12360, under
  # dds_lane_260.
  add_test(
    NAME pf_e2e_fi_rider_stop
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_engines.sh" --lane pfe006-rider-stop
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_fi_rider_stop PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)
  add_test(
    NAME pf_e2e_fi_rider_update
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_engines.sh" --lane pfe006-rider-update
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_fi_rider_update PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)
  add_test(
    NAME pf_e2e_pf002_degrade
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_scenario.sh" --scenario pf002 --degrade sub1
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_selftest_nodist
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/selftest_nodist_expect.sh"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf002_degrade pf_e2e_selftest_nodist PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_200
    TIMEOUT 900)
  # THE SERVICES-UNAVAILABLE MODE. Line L6
  # of tests/tools/lanes.txt: pf002 with sub2 omitted, so the placement is one
  # service short and the application exits 8 (client.services_unavailable)
  # without waiting to its solve timeout (measured 10 of 10, five of them
  # directly after pf_e2e_pf002).
  add_test(
    NAME pf_e2e_pf002_unavailable
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_scenario.sh" --scenario pf002 --omit sub2 --mode unavailable
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf002_unavailable PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_200
    TIMEOUT 900)

  add_test(
    NAME pf_e2e_reuse
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_reuse.sh"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_inline
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_inline.sh"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_reuse pf_e2e_inline PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # The two pause-before-submit modes. run_nested.sh is domain 250 / port
  # 12350 (its DOMAIN default), so they
  # share dds_lane_250 with the reuse and inline lanes above.
  add_test(
    NAME pf_e2e_pf003m_pause_before_submit
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --expect-bounds results1.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_pf003m_pause_before_submit_c1
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit --pause-target cell_c1
            --expect-bounds results1.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_pause_before_submit pf_e2e_pf003m_pause_before_submit_c1 PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # The lane under hold_callback_ms. The root's child-status
  # hook holds the block map it loaded from its pf_Shared slot 1500 ms; the
  # pause ack it holds is the one the root reads just before campaign 2's module
  # retires campaign 1's. Verdict: the base lane's, unchanged, plus
  # assert_nested_chaos.sh's (the knob fired, no crash, rmp left on SIGTERM).
  add_test(
    NAME pf_e2e_pf003m_pause_before_submit_chaos
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --chaos rmp=hold_callback_ms:1500
            --expect-bounds results1.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_pause_before_submit_chaos PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # The readiness barrier under delay_module_adoption_ms. The
  # mid sleeps 2000 ms before it adopts each campaign's module, well inside the
  # root's readiness window: the root waits for its state.module_adopted and
  # only then publishes round 1, so campaign 2's first prices never meet the
  # mid's previous watermark. Verdict: the base lane's (V10), unchanged, plus
  # assert_nested_chaos.sh's (the knob fired, the mid adopted after it, a
  # state.children_ready wait, no transport.stale_reply on any stream).
  add_test(
    NAME pf_e2e_pf003m_pause_before_submit_c1_chaos
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target cell_c1 --chaos rmp2=delay_module_adoption_ms:2000
            --expect-bounds results1.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_pause_before_submit_c1_chaos PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # The barrier's timeout path. The mid's delay (8000 ms)
  # is longer than the root's readiness window (5 s, on the root's line): each
  # campaign ends in the abort envelope naming only the mid,
  # transport.children_not_ready, inside the window -- the hang, named.
  add_test(
    NAME pf_e2e_pf003m_pause_before_submit_c1_chaos_timeout
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target cell_c1 --chaos rmp2=delay_module_adoption_ms:8000
            --service-env rmp=pf.hosting.ready_timeout_s=5
            --expect-abort transport.children_not_ready
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_pause_before_submit_c1_chaos_timeout PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # drop_first_price_samples, the hang's symptom after adoption without the
  # transport. The mid adopts and reports ready, then ignores the first price
  # sample of each campaign: the named outcome is the root's reply-timeout
  # record for the mid (transport.timeout; Abort, the mid's default) and the
  # abort envelope, inside the root's reply deadline (10 s, on the root's line:
  # the 600 s default exceeds the application's 300 s window) plus 60 s.
  add_test(
    NAME pf_e2e_pf003m_pause_before_submit_c1_chaos_drop
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target cell_c1 --chaos rmp2=drop_first_price_samples:1
            --service-env rmp=PF_SUBPROB_REPLY_TIMEOUT_SECONDS=10
            --expect-abort transport.timeout
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_pause_before_submit_c1_chaos_drop PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # The chaos fault client_depart_after_campaign
  # on campaign 1's pf_App -- it deletes its participant the instant its final
  # envelope arrives. V10's own verdict unchanged, plus assert_nested_chaos.sh:
  # the fault fired on app1's stream, nothing refused, no crash marker, app1
  # left on its own, and its departure record says order=orderly.
  add_test(
    NAME pf_e2e_pf003m_pause_before_submit_c1_chaos_depart
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target cell_c1 --chaos app1=client_depart_after_campaign
            --expect-bounds results1.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_pause_before_submit_c1_chaos_depart PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # A STOP BELOW
  # THE ROOT. The root holds campaign 2 at its first round head (every child
  # adopted, no request out) while a `stop` (cmd_HALT) is aimed at the mid's
  # child C1; then the resume, and the definition again as campaign 3. Under
  # the policy substitute (C1's, at the mid) campaign 2 completes without C1:
  # feasible, exit 10, at campaign 1's objective, pricing mixed, C1's block the
  # one entry with the cause stopped. Under abort it ends halted: exit 12, no
  # serviceErrors in the envelope, the diagnostics naming C1. Campaign 3 is
  # served by an ordinary leaf, exit 0. run_nested.sh's stop_verdict.
  add_test(
    NAME pf_e2e_pf003m_stop_c1_substitute
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target plant --pause-hold-seconds 2 --stop cell_c1
            --expect-bounds results1.json=5.0,results3.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_stop_c1_substitute PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)
  # A STOP OF THE ROOT A PAUSE HOLDS: the pause reaches the root before campaign
  # 2 is submitted and holds it at the campaign's start; the stop aimed at the
  # root ends campaign 2 halted, exit 12, at once (inside its 30 s window);
  # campaign 3 is served as campaign 1. run_nested.sh's stop_verdict.
  add_test(
    NAME pf_e2e_pf003m_stop_plant
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target plant --pause-hold-seconds 2 --stop plant --window-seconds 30
            --expect-bounds results1.json=5.0,results3.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_stop_plant PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)
  add_test(
    NAME pf_e2e_pf003m_stop_c1_abort
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target plant --pause-hold-seconds 2 --stop cell_c1 --stop-policy abort
            --expect-bounds results1.json=5.0,results3.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_stop_c1_abort PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # THE NESTED FAULT MATRIX ROWS V6 AND V7 --
  # cell C1, the MID's child, killed before the solve (tests/tools/lanes.txt;
  # tests/e2e/assert_nested_degrade.sh). Under substitute the mid names C1
  # ONCE -- its first inner campaign's window, or the lease when the peer-liveness set
  # marks it lost -- substitutes it, and every later inner campaign names it
  # at once (waited_ms=0; reason=missed_earlier_window): exit 10, feasible 5.0, no bound,
  # the substitution recorded at subproblem:1048/subproblem:10048. Under abort
  # the mid aborts at its first window and the root aborts on the mid: exit 9.
  # Without the missed-window set V6 would wait the whole window in every
  # inner campaign (measured: four 60 s waits, 245 s) and fail.
  add_test(
    NAME pf_e2e_pf003m_degrade_c1_substitute
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --degrade C1 --degrade-mode pre-solve
            --degrade-policy substitute
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_degrade_c1_substitute PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)
  add_test(
    NAME pf_e2e_pf003m_degrade_c1_abort
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --degrade C1 --degrade-mode pre-solve
            --degrade-policy abort
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_degrade_c1_abort PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # THE LATER BURST AT A MID. The root holds
  # campaign 2 while campaign 3 -- the pf003m twin at revision 2, its mid master
  # model's coupling row tightened (optimum 6.0) -- is submitted; the mid holds
  # campaign 3's module (a later revision no update carries) to its release
  # instead of relaying that release early and adopting it inside campaign 2,
  # which loses campaign 2 (exit 9, measured). Campaign 2 answers at its own
  # 5.0, campaign 3 at the twin's 6.0. run_nested.sh's burst_later_verdict.
  add_test(
    NAME pf_e2e_pf003m_burst_later
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target plant --pause-hold-seconds 10 --extra-submissions 1
            --extra-definition tests/fixtures/pf003m/Pf_003_twin_r2.problem.json
            --expect-bounds results1.json=5.0,results2.json=5.0,results3.json=6.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_burst_later PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # The live proof of a spot update of a RESOURCE topology,
  # end to end (run_resource.sh --update-lane: solve pf004b, update robot A's
  # model, solve the committed definition on the same services, compare with a
  # fresh twin). Run on domain 260 / port 12360, run_document.sh's wire, because
  # its twin IS run_document.sh; so it takes dds_lane_260. Not an engine lane:
  # it is in neither PF_E2E_ENGINE_LANES nor the proof reference.
  add_test(
    NAME pf_e2e_pf004b_update
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_resource.sh" --update-lane --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf004b_update PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE CLIENT LEAVES. Application 1 is sent SIGTERM
  # 500 ms after its submission while the root holds its terminal event 8 s;
  # application 2 submits the same definition and must complete on ITS OWN
  # envelope (exit 10, feasible 5.0 over a stand-in for the paused leaf's
  # block, the correlation id it minted), having
  # dropped campaign 1's final as another submission's; app1's exit 143 is
  # named as the kill (run_nested.sh's client_leaves_verdict), plus
  # assert_nested_chaos.sh's. run_nested.sh's wire: dds_lane_250.
  add_test(
    NAME pf_e2e_pf003m_client_leaves
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --app1-kill-after-ms 500 --chaos rmp=delay_terminal_event_ms:8000
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_client_leaves PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # A PAUSE ADDRESSED TO A MASTER. The mid (line_m) is
  # paused before campaign 2 and holds campaign 2 at its first round boundary
  # 50 s under a 60 s window: its clock stops (clock_resumed held_ms ~50 000),
  # it relays the pause to its leaves and resumes them first, and campaign 2
  # completes optimal 5.0 (pause_master_verdict). run_nested.sh's wire.
  add_test(
    NAME pf_e2e_pf003m_pause_line_m
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target line_m --pause-hold-seconds 50 --window-seconds 60
            --expect-bounds results1.json=5.0,results2.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_pause_line_m PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # The ROOT (plant) held 55 s under a 60 s window. It
  # relays the pause to its children -- the mid stops its own clock and relays
  # to its leaves -- and resumes them first, so the mid's inner campaign does
  # not begin with the root's 55 s spent (a mid clock that ran through the hold
  # ended campaign 2 in error, exit 9 on window_exhausted, measured).
  add_test(
    NAME pf_e2e_pf003m_pause_plant
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target plant --pause-hold-seconds 55 --window-seconds 60
            --expect-bounds results1.json=5.0,results2.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_pause_plant PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # AN UPDATE A MID ADOPTS INSIDE A CAMPAIGN. The mid
  # (line_m) is paused before campaign 2 and held 20 s under a 60 s window;
  # update_c2 (line_m and both of its leaves) is applied during the hold, the
  # mid adopts it at its next quiescent point -- inside campaign 2 -- and keeps
  # serving campaign 2 (PF_MID_ITER_CARRIED: its price iteration carried over),
  # its leaves finish campaign 2 on the modules they hold; campaign 2 and
  # campaign 3 (the definition the update committed) both optimal 5.0, no
  # stale or foreign price at the mid's leaves (update_during_hold_verdict).
  # Without the adoption (measured): campaign 2 exit 9 transport.timeout
  # naming the mid, campaign 3 exit 9 transport.children_not_ready naming it.
  add_test(
    NAME pf_e2e_pf003m_update_during_hold
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target line_m --pause-hold-seconds 20 --window-seconds 60
            --update-during-hold "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/pf003m/update_c2.json"
            --expect-bounds results1.json=5.0,results2.json=4.999999999998,results3.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_update_during_hold PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # The same shape with an EXECUTION-only update
  # (innerSolvePolicy converged -> bounded_iterations 1; it republishes line_m
  # alone, so its leaves stay ready under campaign 2's token,
  # PF_READINESS_RETAINED). The mid reads the new policy at the adoption and
  # prices campaign 2's next request under it; campaign 2 and campaign 3 both
  # optimal 5.0 (deterministic: 4 of 4, measured).
  add_test(
    NAME pf_e2e_pf003m_update_during_hold_policy
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target line_m --pause-hold-seconds 20 --window-seconds 60
            --update-during-hold "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/bh2/exec-update-pf003m/update_inner_policy.json"
            --expect-bounds results1.json=5.0,results2.json=4.999999999998,results3.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_update_during_hold_policy PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # The same shape with an update confined to ONE
  # of the mid's children (update_c2_binding.json: cell_c2's engine time limit;
  # it republishes line_m and cell_c2 alone, so cell_c1 stays ready under
  # campaign 2's token, PF_READINESS_RETAINED ... retained_child=10048, and
  # cell_c2 is not retained). update_during_hold_verdict plus
  # --expect-retained 10048 and --expect-republished 10038; campaigns 2 and 3
  # optimal 5.0 as its siblings.
  add_test(
    NAME pf_e2e_pf003m_update_during_hold_mixed
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target line_m --pause-hold-seconds 20 --window-seconds 60
            --update-during-hold "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/bh2/exec-update-pf003m/update_c2_binding.json"
            --expect-retained 10048 --expect-republished 10038
            --expect-bounds results1.json=5.0,results2.json=4.999999999998,results3.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_update_during_hold_mixed PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # AN UPDATE THAT
  # REPUBLISHES THE ROOT, applied while the root (plant) holds campaign 2
  # (paused before campaign 2, held 30 s under a 90 s window;
  # update_root_caps.json: execution.timeLimitSeconds). The document's time
  # limit is stamped on the root AND on every Dantzig-Wolfe mid, so the update
  # names plant and line_m, both execution_changed, and no leaf; the mid
  # adopts revision 2 before campaign 3 (measured: at campaign 2's start,
  # iteration 0, so no PF_MID_ITER_CARRIED line). A
  # root runs one campaign to its envelope before main hands it the next
  # module, so it adopts the update after campaign 2 -- the module keeps
  # campaign 2's correlation id -- and carries campaign 2's price iteration
  # into it (PF_ROOT_ITER_CARRIED); campaign 2 and campaign 3 both optimal
  # 5.0, nothing dropped stale (update_during_hold_root_verdict). Without the
  # carry (measured): no carried line, and a `start` of the adopted module
  # priced campaign 2 again from iteration 1, dropped stale at every child.
  add_test(
    NAME pf_e2e_pf003m_update_during_hold_root
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target plant --pause-hold-seconds 30 --window-seconds 90
            --update-during-hold "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/bh2/exec-update-pf003m/update_root_caps.json"
            --root-update-verdict
            --expect-bounds results1.json=5.0,results2.json=5.0,results3.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_update_during_hold_root PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # `start` AT A ROOT, held by lanes.
  # THE PLAIN START: one campaign, then `pf_App --command start` at the root
  # (plant) against its own snapshot -- the root reruns the previous problem
  # (rerun_previous_problem) to the same optimum; the verdict is campaign 1's
  # and THE RERUN: one more envelope of the
  # root after the start, optimal at campaign 1's objective, and the start's
  # sender exit 0.
  add_test(
    NAME pf_e2e_pf003m_start_reruns
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --start-against submission
            --expect-bounds results1.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_start_reruns PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # THE START AFTER A SELECTIVE UPDATE: update_c2.json applied during solve 1,
  # then `start` at the root against campaign 1's snapshot -- refused at
  # st_COMPLETED by the guard rerun_allowed (`PF_CONTROL: RMP 1038 refused start
  # (command.start_after_update); the campaign stays completed.`, the guard's
  # record), nothing solved, the campaign then served by request_results; the
  # start's sender exits 0, as it does. The runner does not wait for a result
  # of a start it expects refused (--expect-start-refused; ~340 s before).
  add_test(
    NAME pf_e2e_pf003m_start_after_update
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --update-lane --start-against submission
            --request-results-after-start --expect-start-refused completed
            --expect-bounds results1.json=5.0,results3.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_start_after_update PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # THE START AFTER AN UPDATE OF THE ROOT:
  # update_root_caps.json (the root and the mid republished, execution_changed)
  # adopted after solve 1, then `start` at the root -- refused at st_READY
  # (`... the master stays ready.`, the guard's record with
  # action=begin_rmp_solve), nothing solved; the update's verdict is that
  # document's, never update_c2.json's.
  add_test(
    NAME pf_e2e_pf003m_start_after_root_update
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --update-lane
            --update-doc tests/fixtures/bh2/exec-update-pf003m/update_root_caps.json
            --start-against submission --expect-start-refused ready
            --expect-bounds results1.json=5.0,results3.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_start_after_root_update PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # A PATCH DURING A HOLD. The root update lane's
  # shape with a patch in place of the update: while the root (plant) holds
  # campaign 2, tests/fixtures/bh2/exec-update-pf003m/patch_reply_20.json
  # (verb patch, line_m's replyTimeoutSeconds 20, read by the root) against
  # campaign 2's snapshot. The root records state.rmp_patched (relayed=-: a
  # parent-read key is never relayed), the client exits 0 with the record
  # printed, campaign 2's waits after the resume take 20 s
  # (limit_source=patch), campaign 3 (a new token) waits on the knob again,
  # and campaigns 2 and 3 end optimal 5.0 (command_during_hold_verdict).
  add_test(
    NAME pf_e2e_pf003m_patch_during_hold
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target plant --pause-hold-seconds 30 --window-seconds 90
            --command-during-hold "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/bh2/exec-update-pf003m/patch_reply_20.json"
            --expect-bounds results1.json=5.0,results2.json=5.0,results3.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_patch_during_hold PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # THE MODULE BURST. The mid (line_m) holds campaign 2
  # 60 s under a 120 s window while two more submissions of the definition
  # arrive, so each master receives a module while busy and another while the
  # first waits. The RMP module handoff is a queue owned by main: no module
  # discarded on any master (a listener that spun the RMP's one inbound DDS
  # thread 60 s would let every matched peer go not alive at the 15 s lease and
  # discard the module: campaign 4 exit 3, measured), the root serves
  # the campaigns in submission order, and every campaign ends on an envelope
  # (burst_verdict). run_nested.sh's wire.
  add_test(
    NAME pf_e2e_pf003m_module_burst
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target line_m --pause-hold-seconds 60 --window-seconds 120 --extra-submissions 2
            --expect-bounds results1.json=5.0,results2.json=5.0,results3.json=5.0,results4.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_module_burst PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # THE REFUSAL. The burst with seventeen more
  # submissions while the mid holds campaign 2: sixteen wait at the root and
  # are served in submission order, each told its position; the seventeenth
  # (campaign 19) finds the root's queue at its bound and is refused to its
  # application at once (state.submission_refused, scope overall, exit 9)
  # rather than dying on the root's stderr and waiting out its window (exit 3
  # after 120 s). burst_verdict, run_nested.sh's wire.
  add_test(
    NAME pf_e2e_pf003m_module_refused
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target line_m --pause-hold-seconds 60 --window-seconds 120 --extra-submissions 17
            --expect-bounds results1.json=5.0,results2.json=5.0,results3.json=5.0,results4.json=5.0,results5.json=5.0,results6.json=5.0,results7.json=5.0,results8.json=5.0,results9.json=5.0,results10.json=5.0,results11.json=5.0,results12.json=5.0,results13.json=5.0,results14.json=5.0,results15.json=5.0,results16.json=5.0,results17.json=5.0,results18.json=5.0,results19.json=unread
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_module_refused PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # THE REGISTER RESTARTS. pf004b solves campaign 1, waits
  # one heartbeat interval, ends the Register by its pid and relaunches it
  # with its own launch line; the replayed heartbeats -- which carry the ADD's
  # fields -- recreate every row, each registrant answers the new Register's
  # re-announcement request with its ADD, and campaign 2 of the same
  # definition is optimal 40.0 (without the replay: 0 rows and exit 8).
  # run_resource.sh --restart-register on run_document.sh's wire: dds_lane_260.
  add_test(
    NAME pf_e2e_pf004b_register_restart
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_resource.sh" --restart-register --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf004b_register_restart PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # A SERVICE RESTARTS IN PLACE. After campaign 1, robot A
  # (sub1, service 10058) is ended by its pid and relaunched with its own
  # launch line; its re-ADD against its surviving row REPLACES the row and is
  # acknowledged with replaced=1, and campaign 2 is optimal 40.0 with the
  # relaunched robot pricing (without the replacement: a duplicate warning and no
  # acknowledgement). run_resource.sh --restart-service robot_a; dds_lane_260.
  add_test(
    NAME pf_e2e_pf004b_service_restart
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_resource.sh" --restart-service robot_a --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf004b_service_restart PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE STATUS FLOOD AT AN IDLE ROOT. pf004b
  # solves campaign 1; between the campaigns, with the constellation idle,
  # pf_StatusFlood publishes 10,000 foreign state.module_adopted records
  # (origin 999, nobody's child, each a distinct token) on the shared domain;
  # the idle root drops every one of them and counts it, or holds it inside
  # its bound -- none noted, no member made, nothing pending dropped -- and
  # campaign 2 is optimal 40.0 (run_resource.sh --between-campaigns). The RSS
  # is not asserted: the residual is the allocator's and OpenDDS's own (a
  # heap profile shows it). run_document.sh's wire:
  # dds_lane_260.
  add_test(
    NAME pf_e2e_pf004b_status_flood
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_resource.sh" --domain 260 --inforepo-port 12360
            --between-campaigns "${CMAKE_BINARY_DIR}/pf_StatusFlood --count 10000 --origin 999 --min-readers 1 -DCPSInfoRepo $PF_BETWEEN_INFOREPO"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf004b_status_flood PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE WRAPPED ITERATION COUNT ON
  # THE RESOURCE PATH. pf004b solves campaign 1; between the campaigns, at the
  # idle leaf, pf_InjectAllocation publishes two allocations on robot A's own
  # routing key, iterCount 0xffffffff then 1 (the IDL's reset); the leaf's
  # watermark honours the wrap (without the wrap rule it discards the second
  # as stale, measured), the master rejects both answers
  # by name, and campaign 2 is optimal 40.0 (run_resource.sh
  # --allocation-wrap; tests/e2e/assert_resource_wrap.sh). run_document.sh's
  # wire: dds_lane_260.
  add_test(
    NAME pf_e2e_fi_resource_wrap
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_resource.sh" --domain 260 --inforepo-port 12360
            --allocation-wrap "${CMAKE_BINARY_DIR}/pf_InjectAllocation"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_fi_resource_wrap PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE RESOURCE WAIT
  # READS THE LEASE. pf004b with the reply deadline 20 s on every line; robot A
  # is SIGKILLed by the runner after its first cut; the master's next
  # allocation to it is awaited by a child that is gone: the wait ends within
  # the lease (transport.peer_lost phase=reply transition=unmatched, about 2 s
  # after the kill), the outcome is the resource timeout's with peer_lost as
  # its reason, the campaign aborts (exit 9) -- never the 20 s deadline
  # (run_resource.sh --kill-after-first-cut robot_a;
  # tests/e2e/assert_resource_killed.sh). run_document.sh's wire: dds_lane_260.
  add_test(
    NAME pf_e2e_fi_resource_leaf_killed
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_resource.sh" --domain 260 --inforepo-port 12360
            --kill-after-first-cut robot_a
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_fi_resource_leaf_killed PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE BENDERS BURST. pf004b's first
  # campaign, then the root (cell) paused, campaign 2 submitted and held at its
  # first round boundary, two more submissions of the definition sent while it
  # is held, the root resumed: admission on a resource root, BOTH HALVES:
  # campaigns 1 to 4 optimal 40.0 in submission
  # order, each waiting submission told it waits and every one told it started
  # once, nothing dropped as another submission's; each robot holds campaigns
  # 3 and 4 and adopts each at the root's release, the root notes nothing of
  # them before it, and each is dated at its arrival
  # (tests/e2e/assert_resource_burst.sh). run_resource.sh's wire: dds_lane_260.
  add_test(
    NAME pf_e2e_pf004b_burst
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_resource.sh" --extra-submissions 2
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf004b_burst PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE MIXED BURST. The burst above with
  # the two extra submissions of the TWIN (tests/fixtures/pf004b/README: robot
  # A's 5 * xa2 -> 6 * xa2, the same problem id and revision, optimum 42.0):
  # campaigns 1 and 2 optimal 40.0, 3 and 4 optimal 42.0, each answered from
  # its own module (the resource leaf's hold), and the leaves' half and the
  # root's notes asserted (tests/e2e/assert_resource_burst.sh, its third
  # argument the twin's oracle). run_resource.sh's wire: dds_lane_260.
  add_test(
    NAME pf_e2e_pf004b_burst_mixed
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_resource.sh" --extra-submissions 2
            --extra-definition tests/fixtures/pf004b/Pf_004b_twin.problem.json --extra-oracle 42.0
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf004b_burst_mixed PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE LATER-REVISION BURST. The burst above with
  # the two extra submissions of the LATER TWIN (tests/fixtures/pf004b/README:
  # the twin at revision 2, the same problem id), queued behind campaign 2 of
  # revision 1: campaigns 1 and 2 optimal 40.0, 3 and 4 optimal 42.0, each
  # robot holding campaigns 3 and 4 to their release (a resource leaf holds a
  # later-revision module that no update carries; a leaf that adopted
  # campaign 3's on arrival ended campaign 2 optimal 42.0, measured). The verdict is
  # tests/e2e/assert_resource_burst.sh's, with the later twin's oracle; its
  # RESULT line carries its own label, pf004b-burst-later. dds_lane_260.
  add_test(
    NAME pf_e2e_pf004b_burst_later
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_resource.sh" --extra-submissions 2
            --extra-definition tests/fixtures/pf004b/Pf_004b_twin_r2.problem.json --extra-oracle 42.0
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf004b_burst_later PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # A STOP AT A ROBOT. The root holds campaign 2 while robot A is stopped
  # (cmd_HALT); after the resume robot A answers its allocation with
  # state.subproblem_stopped, and the root resolves it AT ONCE
  # (PF_RESOURCE_REPORTED_STOP, not the collection deadline) under the cause
  # stopped; under robot A's policy abort campaign 2 ends halted, exit 12, the
  # diagnostics naming 10058. run_resource.sh's stop_robot_verdict. dds_lane_260.
  add_test(
    NAME pf_e2e_pf004b_stop_robot
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_resource.sh" --extra-submissions 1
            --stop robot_a --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf004b_stop_robot PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # AN UPDATE
  # DURING A BURST IS REFUSED. The update (tests/fixtures/pf004b/
  # update_robot_a.json, robot A 5 * xa2 -> 6 * xa2) is applied while the root
  # holds campaign 2 and campaign 3 waits behind it; the root and robot A print
  # PF_UPDATE refused ... reason=queued_submissions, no service adopts revision
  # 2, and campaigns 1 to 3 answer 40.0. run_resource.sh's
  # update_refused_verdict. dds_lane_260.
  add_test(
    NAME pf_e2e_pf004b_update_during_burst
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_resource.sh" --extra-submissions 1
            --update-during-pause tests/fixtures/pf004b/update_robot_a.json --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf004b_update_during_burst PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # TWO PROBLEMS ON
  # ONE CONSTELLATION. Problem A at revision 2 (the later twin, 42.0), then
  # problem B (pf_004b_robot_cell_other, committed revision 1, the base models,
  # 40.0) on the same running services -- served, not refused stale.
  # run_document.sh installs the root model the documents name
  # (Pf.zpl) from Pf_004b.zpl (--install-as); its two_problems_verdict.
  # dds_lane_260.
  # A CONTINUOUS PRICE BLOCK UNDER CBC. The radio station with its studios'
  # on-air choice continuous and CBC bound at both studios: each child prices
  # by CBC's MIP verb (CBC has no LP verb); optimal 7.0, proven.
  # tests/fixtures/radio_relaxed/README. run_document.sh's wire.
  add_test(
    NAME pf_e2e_radio_relaxed_cbc
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/radio_relaxed/radio_relaxed_cbc.problem.json
            --source-root tests/fixtures/radio_relaxed
            --domain 260 --inforepo-port 12360 --timeout 240 --expect 7.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_radio_relaxed_cbc PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 600)

  # A CHILD LOST BEFORE THE FIRST PRICING ROUND. The radio station with studio
  # 1 (10058) ending its process as it is about to publish its first cost reply
  # (PF_CHAOS=exit_on_price): the root notes it lost in the exchange it waits
  # in and ends the campaign at once over a stand-in for its block -- feasible
  # 7.0, exit 10, the block degraded peer_lost -- inside its 120 s window.
  add_test(
    NAME pf_e2e_radio_lost_studio
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem examples/radio_station/radio.problem.json
            --source-root examples/radio_station --chaos sub1=exit_on_price
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-status feasible --expect-app-exit 10
            --expect-line "app=block 1 \\(subproblem service 10058\\): peer_lost"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_radio_lost_studio PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 600)

  # The two app examples, each run as shipped on the path the runbook documents for them (pf_App --problem): each
  # reads its own master model and holds its objective, 4.75 and 5.33. The document lanes' wire: dds_lane_260.
  add_test(
    NAME pf_e2e_example_pf001
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_generalized.sh"
            --scenario pf001g --domain 260 --inforepo-port 12360 --timeout 240
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_example_pf001 PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 600)
  add_test(
    NAME pf_e2e_example_pf002
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_generalized.sh"
            --scenario pf002g --domain 260 --inforepo-port 12360 --timeout 240
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_example_pf002 PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 600)

  add_test(
    NAME pf_e2e_two_problems
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/pf004b/Pf_004b_twin_r2.problem.json
            --source-root tests/fixtures/pf004b --install-as Pf.zpl=Pf_004b.zpl
            --then tests/fixtures/pf004b/Pf_004b_other.problem.json
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect-bound 42.0 --then-expect-bound 40.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_two_problems PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # TWO PROBLEMS ON ONE CONSTELLATION, THE SECOND'S CHILDREN LARGER. The radio
  # station with three formats a studio (2), then with five (1.5), on the same
  # running services: each studio's price model grows from three columns to
  # five between the campaigns, and the second campaign is answered with its
  # own optimum like the first. tests/fixtures/radio_grow/README.
  add_test(
    NAME pf_e2e_two_problems_child_grows
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/radio_grow/radio_three.problem.json
            --source-root tests/fixtures/radio_grow
            --then tests/fixtures/radio_grow/radio_five.problem.json
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect 2.0 --expect-bound 2.0 --then-expect-bound 1.5
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_two_problems_child_grows PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 600)

  # SYMPHONY AT THE PRICE CHILDREN, two models the engine meets badly.
  # The radio station with promos: a yes-or-no promo per studio sits in the
  # station's row and the objective and in none of its studio's rows (the
  # adapter holds such a column at the bound its cost prefers for each solve);
  # optimal 12. The radio station with two edits, priced with no oracle
  # placed: a round that needs branch and bound is followed by one SYMPHONY's
  # preprocessor alone would finish (the adapter solves with the preprocessor
  # off); optimal 2. tests/fixtures/radio_promo/README, radio_two_edits/README.
  add_test(
    NAME pf_e2e_radio_promo_symphony
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/radio_promo/radio_promo.problem.json
            --source-root tests/fixtures/radio_promo
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect 12.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_radio_two_edits_symphony
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/radio_two_edits/radio.problem.json
            --source-root tests/fixtures/radio_two_edits
            --domain 260 --inforepo-port 12360 --timeout 240
            --key pf.oracle.placement=none
            --expect 2.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_radio_promo_symphony pf_e2e_radio_two_edits_symphony PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 600)

  # Two documents whose right answer is not `optimal`,
  # through run_document.sh's EXPECTED-STATUS mode. idprefix-mid is
  # infeasible by design -- the oracle and the monolith agree -- and its check
  # is the leaf's solver.invalid_result RELAYED by the mid 1048 under
  # subproblem:1048/subproblem:10480 (a descendant whose id the mid's id
  # prefixes). twoblocks-dw (Z57's runtime twin) is refused at the
  # RMP setup: exit 9 with zimpl.column_spans_two_blocks. Domain 260.
  add_test(
    NAME pf_e2e_idprefix-mid
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/idprefix-mid/definition.problem.json
            --source-root tests/fixtures/bh2/idprefix-mid
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect-status infeasible --expect infeasible --agree
            --expect-record solver.invalid_result@subproblem:1048/subproblem:10480
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_twoblocks-dw
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/twoblocks-dw/definition.problem.json
            --source-root tests/fixtures/bh2/twoblocks-dw
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect-code zimpl.column_spans_two_blocks
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_idprefix-mid pf_e2e_twoblocks-dw PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # cbc at a price leaf. The ladder's fixture d2-dw-leaf-cbc binds cbc at both
  # priceSubproblem leaves over binary blocks; the campaign ends optimal at 4.0,
  # every leaf answering, and the monolith agrees. It is the lane behind the
  # reviewer's proven row cbc@priceSubproblem@1,dip@priceMaster@0
  # (tests/e2e/coverage.tsv and pf_DeepCheck.cpp's coverageTable()).
  # dds_lane_260.
  add_test(
    NAME pf_e2e_dw_leaf_cbc
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bhs/d2-dw-leaf-cbc/definition.problem.json
            --source-root tests/fixtures/bhs/d2-dw-leaf-cbc
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect 4.0 --agree
            --expect-bound 4.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_dw_leaf_cbc PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # TWO CROSS-COMPONENT DOCUMENTS whose leaves are each exact and whose wrong
  # composition would still look locally right (tests/fixtures/cross_component):
  # tied_child_minima -- both leaves' exact minima tie at the optimal linking
  # dual and the tied minimizers together violate the linking equality; a
  # search that takes the children's minimizers as the plan publishes 0, the
  # optimum is 1. hidden_integer_choice -- each leaf's binary choice sets the
  # quantity the root pays for; the relaxation takes half a choice (3), the
  # optimum is 6, and the live bound does not close its integer certificate,
  # so the word is proven_under_contract (shipped_models). Both through the
  # monolith agreement. dds_lane_260.
  add_test(
    NAME pf_e2e_tied_child_minima
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/cross_component/tied_child_minima/definition.problem.json
            --source-root tests/fixtures/cross_component/tied_child_minima
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect 1.0 --agree
            --expect-bound 1.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_hidden_integer_choice
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/cross_component/hidden_integer_choice/definition.problem.json
            --source-root tests/fixtures/cross_component/hidden_integer_choice
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect 6.0 --agree
            --expect-bound 6.0 --expect-proof proven_under_contract
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_tied_child_minima pf_e2e_hidden_integer_choice PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # A DECLARED PRICING-CALL CEILING, ending a root's campaign as a LIMIT: the
  # known-limit fixture tests/fixtures/known_limit_pricing_ceiling, its root
  # master binding declaring solver.limits.pricingCallCeiling 1, run through
  # run_document.sh in its expected-status mode (iteration_limit, exit 10, the
  # master's adoption and terminal records) by
  # tests/e2e/assert_pricing_ceiling.sh, which reads the declared value from
  # the document and finds it in the envelope's solver.pricing_ceiling
  # diagnostic and on the master's own records. Not in tests/tools/lanes.txt;
  # dds_lane_260.
  add_test(
    NAME pf_e2e_pricing_ceiling
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/assert_pricing_ceiling.sh"
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pricing_ceiling PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE FRONT DOOR'S LANES (chaos_mode.md s7: a defined fault has a lane).
  # Each arms one `ovr`
  # knob through run_document.sh's --chaos and passes on the NAMED refusal,
  # exit 9 at once: the missing mid master (a d3 graph), a failed module write
  # (the root's RMP module, the 3rd write; a leaf's subproblem module, the
  # 1st), a map the map reader cannot read, and the UnmatchedBegin branch.
  # The UnmatchedBegin lane arms the knob with `:once` and
  # submits the same document again (--then): the first submission is NACKed
  # data.parse_failed, the SAME service serves the second, optimal 5.0
  # (--expect-line on app2's own result lines, and --then-expect-bound on its
  # bound, which the refusal mode compares as the status mode does).
  add_test(
    NAME pf_e2e_nack-reject
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/midguar-d3/definition.problem.json
            --source-root tests/fixtures/bh2/midguar-d3
            --domain 260 --inforepo-port 12360 --timeout 240
            --chaos ovr=reject_graph:missing_mid_master --expect-code validation.invalid_data
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_nack-write-root
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/smoke-d2-dw/definition.problem.json
            --source-root tests/fixtures/bh2/smoke-d2-dw
            --domain 260 --inforepo-port 12360 --timeout 240
            --chaos ovr=fail_module_publish:3 --expect-code transport.write_failed
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_nack-write-sub
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/smoke-d2-dw/definition.problem.json
            --source-root tests/fixtures/bh2/smoke-d2-dw
            --domain 260 --inforepo-port 12360 --timeout 240
            --chaos ovr=fail_module_publish:1 --expect-code transport.write_failed
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_nack-corrupt-map
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/smoke-d2-dw/definition.problem.json
            --source-root tests/fixtures/bh2/smoke-d2-dw
            --domain 260 --inforepo-port 12360 --timeout 240
            --chaos ovr=corrupt_map:2:once --expect-code graph.reconstruct_failed
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_nack-unmatched-begin
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/smoke-d2-dw/definition.problem.json
            --source-root tests/fixtures/bh2/smoke-d2-dw
            --domain 260 --inforepo-port 12360 --timeout 240
            --chaos ovr=reject_graph:unmatched_begin:once --expect-code data.parse_failed
            --then tests/fixtures/bh2/smoke-d2-dw/definition.problem.json
            "--expect-line" "app2=^  status += optimal$" "--expect-line" "app2=^  objective += 5$"
            --then-expect-bound 5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_nack-reject pf_e2e_nack-write-root pf_e2e_nack-write-sub
                       pf_e2e_nack-corrupt-map pf_e2e_nack-unmatched-begin PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # The terminal family's lanes. unb-dw-lp is the unbounded block's
  # permanent witness (clp leaves prove each block unbounded: error exit 7,
  # ONE solver.block_unbounded per block, published by the leaf); setupfail-root
  # and setupfail-mid are setup rejections (exit 9 at once, data.mapping_failed;
  # the mid's scope reaches the document); midobj-d3: a mid's proved inner
  # infeasibility is the verdict (infeasible, exit 2, agree=yes).
  add_test(
    NAME pf_e2e_unb-dw-lp
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/unb-dw-lp/definition.problem.json
            --source-root tests/fixtures/bh2/unb-dw-lp
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect-status error
            --expect-record solver.block_unbounded@subproblem:20048
            --expect-record solver.block_unbounded@subproblem:20038
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_setupfail-root
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/setupfail-root/definition.problem.json
            --source-root tests/fixtures/bh2/setupfail-root
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect-code data.mapping_failed
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_setupfail-mid
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/setupfail-mid/definition.problem.json
            --source-root tests/fixtures/bh2/setupfail-mid
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect-code data.mapping_failed
            --expect-record data.mapping_failed@subproblem:1048
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_midobj-d3
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/midobj-d3/definition.problem.json
            --source-root tests/fixtures/bh2/midobj-d3
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect-status infeasible --expect infeasible --agree
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_unb-dw-lp pf_e2e_setupfail-root pf_e2e_setupfail-mid
                       pf_e2e_midobj-d3 PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # The engines. gap-highs-dw: HiGHS proves only at zero gap; leaf 20048's two
  # integer points lie 5 apart at -1e5, inside the default mip_rel_gap; the
  # oracle is the authored -100014, not HiGHS.
  add_test(
    NAME pf_e2e_gap-highs-dw
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/gap-highs-dw/definition.problem.json
            --source-root tests/fixtures/bh2/gap-highs-dw
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect -100014
            --expect-bound -100014.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  # unb-dw as authored reaches the probed-unbounded terminal in every run measured (8/8:
  # the leaves dual_infeasible, the envelope error with the master's
  # solver.block_unbounded diagnostic, pricing distributed), but its leaves'
  # two records reached the application in only 6 of 8 (the campaign ends a
  # round earlier than unb-dw-lp's) -- its lane is the drain lane below;
  # unb-dw-lp and unb-dw-cbc carry the terminal's lanes.
  # unb-dw-cbc: the cbc map asks unbounded before infeasible, and
  # a finished Cbc search with no solution is a proof of infeasibility only
  # over a bounded relaxation; this block's is unbounded and its MIP feasible.
  add_test(
    NAME pf_e2e_unb-dw-cbc
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/unb-dw-cbc/definition.problem.json
            --source-root tests/fixtures/bh2/unb-dw-cbc
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect-status error
            --expect-record solver.block_unbounded@subproblem:20048
            --expect-record solver.block_unbounded@subproblem:20038
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_gap-highs-dw pf_e2e_unb-dw-cbc PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # The engines and the wire. wire-third-dw: the price wire carries doubles;
  # 1/3 reaches the master as 1/3, objective 1, agree=yes.
  add_test(
    NAME pf_e2e_wire-third-dw
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/wire-third-dw/definition.problem.json
            --source-root tests/fixtures/bh2/wire-third-dw
            --domain 260 --inforepo-port 12360 --timeout 240
            --agree --expect 1
            --expect-bound 1.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_wire-third-dw PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # The proof family. negcost-besteffort: a
  # best_effort block's unproven closing claim settles the campaign feasible,
  # unproven, exit 10, the claim named; the knob forces 10058's rounds
  # unproven; midbesteffort-d3 the same through a mid (the mid replies
  # best_effort; the knob forces leaf 20048). The runner judges a non-optimal
  # envelope by its status only (STATUS FIRST), so the lines name the status.
  add_test(
    NAME pf_e2e_negcost-besteffort
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/negcost-besteffort/definition.problem.json
            --source-root tests/fixtures/bh2/negcost-besteffort
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect-status feasible --expect-incumbent -10
            --expect-line "rmp=PF_HONEST_MID event=reply .* child=10058 token=best_effort"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_midbesteffort-d3
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/midbesteffort-d3/definition.problem.json
            --source-root tests/fixtures/bh2/midbesteffort-d3
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect-status feasible
            --expect-line "rmp=PF_HONEST_MID event=reply .* child=1048 token=best_effort"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_negcost-besteffort PROPERTIES
    ENVIRONMENT "PF_PRICING_FORCE_UNPROVEN=10058")
  set_tests_properties(pf_e2e_midbesteffort-d3 PROPERTIES
    ENVIRONMENT "PF_PRICING_FORCE_UNPROVEN=20048")
  set_tests_properties(pf_e2e_negcost-besteffort pf_e2e_midbesteffort-d3 PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)
  # setupfail-leaf, the leaf's setup rejection: smoke-d2-dw with the test-only
  # fault setup_fail on leaf 20048's launch line; the leaf's correlated-by-token
  # rejection is relayed by the root, exit 9 in seconds, the code at overall
  # and at the leaf's scope (without it: children_not_ready when the readiness window closes).
  add_test(
    NAME pf_e2e_setupfail-leaf
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/smoke-d2-dw/definition.problem.json
            --source-root tests/fixtures/bh2/smoke-d2-dw
            --domain 260 --inforepo-port 12360 --timeout 240
            --chaos sub1=setup_fail --expect-code compile.failed
            --expect-record compile.failed@subproblem:20048
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_setupfail-leaf PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)
  # A SERVICE WITHOUT THE CHANNEL IT ANSWERS OR IS CONTROLLED ON DOES NOT
  # START: smoke-d2-dw's staging with the test-only fault fail_channel_setup
  # on ONE service's launch line, that service launched alone beside the
  # register service (--expect-refused-start). The OverallProblem service
  # whose status writer could not be set up, and the root master whose
  # control-commands reader could not, each name the failure, register
  # nothing and exit 1; a service still running after 60 s fails its lane.
  add_test(
    NAME pf_e2e_refused-start-distributor
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/smoke-d2-dw/definition.problem.json
            --source-root tests/fixtures/bh2/smoke-d2-dw
            --domain 260 --inforepo-port 12360 --timeout 240
            --chaos ovr=fail_channel_setup
            --expect-refused-start "ovr=could not set up its status writer"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_refused-start-master
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/smoke-d2-dw/definition.problem.json
            --source-root tests/fixtures/bh2/smoke-d2-dw
            --domain 260 --inforepo-port 12360 --timeout 240
            --chaos rmp=fail_channel_setup
            --expect-refused-start "rmp=could not set up its control-commands reader"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_refused-start-distributor pf_e2e_refused-start-master PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # The late results reader's lane. The pause-before-submit constellation with
  # the test-only fault delay_results_reader_ms on campaign 1's application: its
  # results reader is created 3 s late, so the root's envelope (about 100 ms
  # after the submission) would precede it; the submit path's match wait holds
  # the submission until the DataReader is matched with both masters. PASS:
  # campaign 1 exit 0, optimal; campaign 2, over a stand-in for the paused
  # leaf's block, exit 10, feasible at campaign 1's objective (without the match
  # wait: campaign 1 exit 3 after its 300 s window).
  add_test(
    NAME pf_e2e_pf003m_results_match
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --chaos app1=delay_results_reader_ms:3000
            --expect-bounds results1.json=5.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_results_match PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # unb-dw as authored (highs MIP leaves; the probed-unbounded terminal): the
  # campaign ends a round before unb-dw-lp's, so the leaves' two records race
  # the application's departure on the root's envelope; the client drains the
  # status channel for the origins the envelope names before it departs
  # (without the drain both records arrived in 17 of 20 runs, with it 20 of 20).
  add_test(
    NAME pf_e2e_unb-dw
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/unb-dw/definition.problem.json
            --source-root tests/fixtures/bh2/unb-dw
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect-status error
            --expect-record solver.block_unbounded@subproblem:20048
            --expect-record solver.block_unbounded@subproblem:20038
            --expect-line "app=PF_RESULTS: drained 2 of 2 named scopes"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_unb-dw PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE WINDOW EXHAUSTED
  # IN CAMPAIGN TIME. The root update lane's shape: plant paused before campaign
  # 2, held 5 s under a 60 s window, leaf 10048 (sub2) ignoring the mid's
  # first price. The mid's wait for it runs to its bound and the mid's share
  # of the window is then spent: every campaign ends error, app exit 9, the
  # application receiving transport.window_exhausted at subproblem:1048 and
  # the envelope the mid's solver.invalid_result naming it; the application's
  # own window never runs out (no client.results_timeout). The terminal and
  # the window-expiry code as the application RECEIVES it
  # (window_exhausted_verdict).
  add_test(
    NAME pf_e2e_pf003m_window_exhausted
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_nested.sh" --pause-when before-submit
            --pause-target plant --pause-hold-seconds 5 --window-seconds 60
            --chaos sub2=drop_first_price_samples:1 --expect-window-exhausted
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf003m_window_exhausted PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_250
    TIMEOUT 900)

  # AN EXECUTION CHANGE NAMES THE
  # NODES THAT READ IT. The update lane's constellation (pf004b) with the
  # shipped example's change -- execution.timeLimitSeconds 90.0, merge_patch,
  # interrupt auto; tests/fixtures/bh2/exec-update-pf004b/update_time_limit.json
  # is a copy of the shipped example with only update.problemId and
  # update.baseRevision changed (the example itself names the re-authored
  # factory_nested_mixed at revision 1; the fixture's README) -- applied after
  # campaign 1: the set is the
  # root alone, reason execution_changed, distributed and adopted at revision
  # 2, the revision-2 snapshot and the committed definition carry 90, no robot
  # adopts anything, and the committed definition then completes on the same
  # services (exec_update_verdict) -- not exit 4, "names no module to
  # redistribute" (measured without the rule). run_resource.sh's wire: dds_lane_260.
  add_test(
    NAME pf_e2e_pf004b_exec_update
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_resource.sh" --update-lane
            --update-doc tests/fixtures/bh2/exec-update-pf004b/update_time_limit.json
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_pf004b_exec_update PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # The three per-binding limits, each biting at the
  # value its document declares, with its source named on the master's own
  # record (--expect-line greps the service's stream). limits-reply: leaf 20048
  # ignores its first price (the chaos fault), and the root's wait for it ends
  # at the declared 3 s; the root prices the block on its own copy of it, and
  # a campaign that finishes over a stand-in claims no proof of the original
  # problem: feasible, exit 10, the block named.
  # limits-readiness: leaf 20048 adopts 8 s late, and the
  # root's declared 5 s readiness window names it children_not_ready.
  # limits-innerbound (midres-cap's shape): the Benders mid's own
  # innerIterationBound 1 under a converged document truncates its first
  # inner campaign. CMake splits a COMMAND argument on ';', so the patterns
  # match a record's '; ' with '.'. No env knob on any line: the
  # document is the only source of each limit.
  add_test(
    NAME pf_e2e_limits-reply
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-reply/definition.problem.json
            --source-root tests/fixtures/bh2/limits-reply
            --domain 260 --inforepo-port 12360 --timeout 120
            --chaos sub1=drop_first_price_samples:1
            --expect-status feasible
            --expect-app-exit 10
            --expect-line "app=client.completed_degraded.*status=feasible. exit=10. substituted=1"
            --expect-line "rmp=wait=reply.*limit_seconds=3. limit_source=binding"
            --expect-line "rmp=subproblem_service_id=20048. timeout_seconds=3. limit_source=binding"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  # The readiness record's waited_ms has its lower bound 10 ms under the
  # 5000 ms window: the master reads waited_ms off the steady clock, truncated
  # to whole milliseconds, just before it compares the clock with the
  # deadline, so a wait that ends at the deadline can record 4999.
  add_test(
    NAME pf_e2e_limits-readiness
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-readiness/definition.problem.json
            --source-root tests/fixtures/bh2/limits-readiness
            --domain 260 --inforepo-port 12360 --timeout 120
            --chaos sub1=delay_module_adoption_ms:8000
            --expect-code transport.children_not_ready
            --expect-line "rmp=outcome=not_ready. children=[0-9,]+. missing=20048.*waited_ms=(499[0-9]|5[0-9]{3}). window_seconds=5.*knob_seconds=1200.*limit_seconds=5. limit_source=binding"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_limits-innerbound
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-innerbound/definition.problem.json
            --source-root tests/fixtures/bh2/limits-innerbound
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-status optimal --expect 1 --agree
            --expect-line "rmp2=innerSolvePolicy=bounded_iterations .*bound=1 limit_source=binding"
            --expect-line "rmp2=PF_MID_INNER_END .*innerTruncated=1"
            # the published objective is the root's incumbent as the search holds it, 0.999999999999: its exact
            # value is 1, and the difference lies within the noise the incumbent's exact check allows
            # (PF_EXACT_INCUMBENT event=within_noise); the bound equals that objective. The proof's allowance
            # accepts nothing in this campaign (allowance_accepted=0 on the root's campaign record).
            --expect-bound 0.999999999999
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_limits-reply PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)
  set_tests_properties(pf_e2e_limits-readiness PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)
  set_tests_properties(pf_e2e_limits-innerbound PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE ENGINE TIME LIMIT, one lane per engine family.
  # tests/fixtures/bh2/limits-engine: one slow price leaf (20048) under a root
  # whose rmp_ row never binds, solver.limits.engineTimeLimitSeconds 2 on its
  # binding. highs, cbc and symphony price a market split their unlimited
  # solve takes 23 s, 218 s and 35 s to prove: each stops at the declared 2 s
  # holding an incumbent (termination=time_limit with the limit and its
  # source), an improving one is filed as a truncated column, the one that
  # claims nothing improves is best_effort, and the campaign settles feasible,
  # unproven, exit 10. clp prices a dense LP (22 s unlimited): stopped at 2 s
  # it holds no feasible point, fails the solve (termination=time_limit), and
  # the default policy substitutes the block: the root prices it on its own
  # copy, and a campaign that finishes over a stand-in claims no proof of the
  # original problem -- feasible, exit 10, pricing mixed.
  # CMake splits a COMMAND argument on ';', so '. ' stands for '; '.
  add_test(
    NAME pf_e2e_limits-engine-highs
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-engine/highs.problem.json
            --source-root tests/fixtures/bh2/limits-engine
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-status feasible
            --expect-line "sub1=engine=highs. termination=time_limit.*at_alpha=1. limit_seconds=2. limit_source=binding"
            --expect-line "rmp=event=closing_claim_best_effort.*subproblem_service_id=20048.*token=best_effort"
            --expect-line "rmp=bound_seconds=14. wait=reply.*limit_seconds=14. limit_source=derived"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_limits-engine-cbc
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-engine/cbc.problem.json
            --source-root tests/fixtures/bh2/limits-engine
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-status feasible
            --expect-line "sub1=engine=cbc. termination=time_limit.*at_alpha=1. limit_seconds=2. limit_source=binding"
            --expect-line "rmp=event=closing_claim_best_effort.*subproblem_service_id=20048.*token=best_effort"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_limits-engine-symphony
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-engine/symphony.problem.json
            --source-root tests/fixtures/bh2/limits-engine
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-status feasible
            --expect-line "sub1=engine=symphony. termination=time_limit.*at_alpha=1. limit_seconds=2. limit_source=binding"
            --expect-line "rmp=event=closing_claim_best_effort.*subproblem_service_id=20048.*token=best_effort"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_limits-engine-clp
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-engine/clp.problem.json
            --source-root tests/fixtures/bh2/limits-engine
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect-status feasible
            --expect-app-exit 10
            --expect-line "sub1=solver=clp. termination=time_limit. limit_seconds=2. limit_source=binding"
            --expect-line "rmp=DEGRADED: block 0 was priced locally .degraded. because subproblem service 20048 returned reported_failure"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_limits-engine-highs pf_e2e_limits-engine-cbc
                       pf_e2e_limits-engine-symphony pf_e2e_limits-engine-clp PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # HIGHS'S LP VERB HONOURS THE LIMIT.
  # tests/fixtures/bh2/limits-engine/highs_lp.problem.json: clp's dense LP leaf
  # (role price_subproblem_lp) on highs with engineTimeLimitSeconds 2. The LP
  # verb sets HiGHS's time_limit; the solve stops at 2 s holding no primal
  # feasible point, so the round fails termination=time_limit and the default
  # policy substitutes the block (feasible over the stand-in, exit 10, pricing
  # mixed), as clp's lane does.
  # An LP verb that set no limit could solve 5 s and 20 s, optimal,
  # while the round's record printed limit_seconds=2.
  add_test(
    NAME pf_e2e_limits-engine-highs-lp
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-engine/highs_lp.problem.json
            --source-root tests/fixtures/bh2/limits-engine
            --domain 260 --inforepo-port 12360 --timeout 240
            --expect-status feasible
            --expect-app-exit 10
            --expect-line "sub1=engine=highs. role=price_subproblem_lp. ms=2[0-9][0-9][0-9]([.][0-9]+)?. status=unknown"
            --expect-line "sub1=solver=highs. termination=time_limit. limit_seconds=2. limit_source=binding"
            --expect-line "rmp=DEGRADED: block 0 was priced locally .degraded. because subproblem service 20048 returned reported_failure"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_limits-engine-highs-lp PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # A RUNNING WAIT KEEPS ITS DEADLINE, THE NEXT ONE
  # TAKES THE PATCH. highs.problem.json (the leaf's 2 s engine limit, the
  # root's waits derived 14) with tests/fixtures/bh2/limits-engine/
  # patch_reply_1.json (nb_leaf_a's replyTimeoutSeconds 1, read by the root)
  # issued 1 s after the submission, inside round 2's wait: that wait keeps
  # its 14 s and completes on the leaf's 2 s answer; the root applies the
  # patch at round 3's head (state.rmp_patched, relayed=-); round 3's wait
  # takes 1 s, limit_source=patch, and times out on the leaf's 2 s solve
  # (transport.timeout ... limit_source=patch); the default policy prices the
  # block on the root's own copy of it and the campaign ends feasible 1.0,
  # exit 10 (over a stand-in it claims no proof). A root reads a patch only
  # at a round's head, so a patch issued during a campaign's LAST round is
  # refused after it (between_campaigns=1). CMake splits on ';': '.' stands
  # for it.
  add_test(
    NAME pf_e2e_patch-reply-nextwait
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-engine/highs.problem.json
            --source-root tests/fixtures/bh2/limits-engine
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-status feasible --command-wait 60
            --expect-app-exit 10
            --command-after 1 "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/bh2/limits-engine/patch_reply_1.json"
            --expect-line "cmd_after=state.rmp_patched phase=patch. targets=20048. keys=replyTimeoutSeconds=1. applied=replyTimeoutSeconds=1. relayed=-. acked=0. .*applies_from=next_wait"
            --expect-line "rmp=bound_seconds=14. wait=reply.*limit_seconds=14. limit_source=derived"
            --expect-line "rmp=bound_seconds=1. wait=reply.*limit_seconds=1. limit_source=patch"
            --expect-line "rmp=round=3. block=0. subproblem_service_id=20048. timeout_seconds=1. limit_source=patch"
            --expect-line "rmp=DEGRADED: block 0 was priced locally .degraded. because subproblem service 20048 returned reply_timeout"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_patch-reply-nextwait PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # A TEMPLATE PATCH RELAYED TO A LEAF.
  # highs.problem.json with tests/fixtures/bh2/limits-engine/
  # patch_engine_1.json (modelRefs [tmpl_l0], resolved by the client to
  # 20048; engineTimeLimitSeconds 2 -> 1) issued 1 s after the submission.
  # At round 3's head the root applies the derived mirror's follow
  # (childTimeLimitSeconds 1) and relays cmd_PATCH to 20048 alone,
  # state.rmp_patched ... relayed=20048. acked=1; the leaf records
  # state.subproblem_patched (applies_from=next_solve); the solve in flight
  # kept its 2 s (limit_source=binding), the next stops at about 1 s
  # (limit_seconds=1. limit_source=patch); the root's next wait is 13
  # (1 + 12), derived, where it is 14; the campaign ends feasible, exit 10,
  # as the engine lane does.
  add_test(
    NAME pf_e2e_patch-template-engine
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-engine/highs.problem.json
            --source-root tests/fixtures/bh2/limits-engine
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-status feasible --command-wait 60
            --command-after 1 "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/bh2/limits-engine/patch_engine_1.json"
            --expect-line "cmd_after=state.rmp_patched phase=patch. targets=20048. keys=engineTimeLimitSeconds=1. applied=childTimeLimitSeconds=1. relayed=20048. acked=1. .*applies_from=next_wait"
            --expect-line "sub1=state.subproblem_patched.*applied=engineTimeLimitSeconds=1. applies_from=next_solve"
            --expect-line "sub1=termination=time_limit.*limit_seconds=2. limit_source=binding"
            --expect-line "sub1=termination=time_limit.*limit_seconds=1. limit_source=patch"
            --expect-line "rmp=bound_seconds=13. wait=reply.*limit_seconds=13. limit_source=derived"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_patch-template-engine PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE APPLICATION'S OWN WINDOW EXPIRY.
  # highs.problem.json under a 30 s window, its root paused at 0 s
  # (tests/fixtures/bh2/limits-engine/pause_root.json): the root reads the
  # pause at a round's head and holds, its clock stopped, and a pause does not
  # hold the application's --wait. The application's window ends:
  # the plain ERROR line, then client.results_timeout (window_source=argument,
  # waited_ms about 30000, submission=started, heard= naming the root's
  # scope), the document's one serviceErrors[] entry of scope client, exit 3.
  # --app-grace: the runner's wait on the application outlasts its window.
  # --command-wait 20: a root reads a command at a round's head, and the
  # oracle's integer solve at the campaign's start runs to its cap on this
  # model (pf.oracle.mip_s, 10 s) before the first head, so the pause is
  # acknowledged about 10 s after it is issued.
  # CMake splits a COMMAND argument on ';', so the patterns match it with '.'.
  add_test(
    NAME pf_e2e_client-results-timeout
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-engine/highs.problem.json
            --source-root tests/fixtures/bh2/limits-engine
            --domain 260 --inforepo-port 12360 --timeout 30 --app-grace 30
            --command-wait 20
            --command-after 0 "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/bh2/limits-engine/pause_root.json"
            --expect-code client.results_timeout --expect-exit 3
            --expect-record client.results_timeout@client
            --expect-line "app=ERROR: no final result arrived within 30s for correlation"
            --expect-line "app=client.results_timeout.*window_seconds=30. window_source=argument. waited_ms=30[0-9][0-9][0-9]. submission=started. heard=[^ ]*overall"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_client-results-timeout PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # A COMMAND NOBODY
  # ACKNOWLEDGED IN TIME. highs_control.problem.json (no limit: round 2 is the
  # leaf's 22.8 s solve) with patch_reply_5.json issued 3 s after the
  # submission under --command-wait 5: the root is inside round 2's wait and
  # reads commands only at a round's head, so the command ends NO ACK, the
  # plain line, command.not_acknowledged (verb=patch, acknowledged=0,
  # waited_ms about 5000), exit 3; the campaign completes optimal 1.0 and the
  # root refuses the queued patch after it (reply.foreign_submission ...
  # kind=patch ... between_campaigns=1).
  add_test(
    NAME pf_e2e_command-not-acknowledged
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-engine/highs_control.problem.json
            --source-root tests/fixtures/bh2/limits-engine
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-status optimal --expect 1 --command-wait 5
            --command-after 3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/bh2/limits-engine/patch_reply_5.json"
            --command-expect-exit 3
            --expect-line "cmd_after=PF_COMMAND: NO ACK from node n0_root"
            --expect-line "cmd_after=command.not_acknowledged.*verb=patch. targets=1. acknowledged=0. unacknowledged=n0_root/1038. waited_ms=5[0-9][0-9][0-9]"
            --expect-line "rmp=reply.foreign_submission.*kind=patch.*between_campaigns=1"
            --expect-bound 1.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_command-not-acknowledged PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE APPLICATION ALONE. pf_App submits
  # smoke-d2-dw with no DCPSInfoRepo on the lane's port (run_client_alone.sh
  # starts nothing else): the participant cannot be created
  # (transport.initialization_failed) and the application ends exit 6, no
  # signal (measured without the guard: SIGSEGV, exit 139).
  add_test(
    NAME pf_e2e_client-no-inforepo
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_client_alone.sh"
            --problem tests/fixtures/bh2/smoke-d2-dw/definition.problem.json
            --source-root tests/fixtures/bh2/smoke-d2-dw
            --domain 260 --inforepo-port 12360 --wait 30
            --expect-exit 6 --expect-stderr "transport.initialization_failed"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_client-no-inforepo PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # A STOP AT A ROOT ENDS ITS
  # CAMPAIGN WITH A `halted` ENVELOPE. highs.problem.json (three rounds of
  # about 2 s) with stop_root.json (verb stop, cmd_HALT on the wire, at the
  # root n0_root) issued 0 s after the submission: the root takes the HALT at
  # a round's head and publishes ONE final envelope, status halted, no
  # objective; the application exits 12 within seconds, not after its 60 s
  # window (without the halted envelope: no envelope, client.results_timeout,
  # exit 3 after the window). THE TIMING RULE: a run whose campaign completed
  # (exit 10) before the stop is read is that timing, rerun once.
  add_test(
    NAME pf_e2e_stop-root-halted
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-engine/highs.problem.json
            --source-root tests/fixtures/bh2/limits-engine
            --domain 260 --inforepo-port 12360 --timeout 60
            --expect-status halted --expect-app-exit 12
            --command-after 0 "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/bh2/limits-engine/stop_root.json"
            --expect-line "rmp=HALT: the root's campaign in flight ends with a final halted envelope"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_stop-root-halted PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE LIVENESS EXCLUSION, SAID. pf004b
  # with a 5 s liveness window and a 1 s heartbeat on every process's line;
  # after every registration the OverallProblem service (the one service the
  # submission queries; the masters and robots are placed) is ended by
  # SIGKILL so that its Register row stays, and the submission follows 8 s
  # later: the Register leaves it out and says so --
  # registry.liveness_excluded naming 1025, the reply's count -- and the
  # client's shortfall report is followed by client.services_unavailable
  # with liveness_excluded=1; exit 8.
  add_test(
    NAME pf_e2e_liveness-excluded
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_resource.sh" --stale-service ovr
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_liveness-excluded PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    ENVIRONMENT "PF_LIVENESS_WINDOW_SECONDS=5;PF_HEARTBEAT_SECONDS=1"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE CLIENT'S CODES ASSERTED,
  # with a DCPSInfoRepo and one service or none (run_client_alone.sh
  # --inforepo [--service ovr]) and tests/fixtures/bh2/client-alone/ (a
  # snapshot of a real smoke-d2-dw submission, copied unchanged). E15: a pause
  # with no service -- command.no_match, exit 6 after its 5 s --wait. E16: an
  # execution update with no service -- transport.no_match, match_wait_s=60,
  # exit 6 after about 60 s. E19: a submission with the OverallProblem
  # service alone and no Register -- transport.timeout phase=registry_reply,
  # exit 6 after 30 s. E18: the update with the OverallProblem service alone,
  # which never answers it -- transport.timeout phase=update_answer, exit 6
  # after its 10 s --wait. E17 (transport.acknowledgment_failed) has no lane:
  # it needs a matched reader that does not acknowledge, which no shape
  # without a fault gives.
  add_test(
    NAME pf_e2e_client-command-no-match
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_client_alone.sh" --inforepo
            --command tests/fixtures/bh2/client-alone/pause_root.json
            --against tests/fixtures/bh2/client-alone/smoke-d2-dw.topology.json
            --source-root tests/fixtures/bh2/smoke-d2-dw
            --domain 260 --inforepo-port 12360 --wait 5
            --expect-exit 6 --expect-stderr "command.no_match.*both_ways_participants=0/3"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_client-update-no-match
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_client_alone.sh" --inforepo
            --update tests/fixtures/bh2/client-alone/update_time_limit.json
            --against tests/fixtures/bh2/client-alone/smoke-d2-dw.topology.json
            --source-root tests/fixtures/bh2/smoke-d2-dw
            --domain 260 --inforepo-port 12360 --wait 30
            --expect-exit 6 --expect-stderr "transport.no_match.*match_wait_s=60"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_client-register-no-reply
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_client_alone.sh" --inforepo --service ovr
            --problem tests/fixtures/bh2/smoke-d2-dw/definition.problem.json
            --source-root tests/fixtures/bh2/smoke-d2-dw
            --domain 260 --inforepo-port 12360 --wait 30
            --expect-exit 6 --expect-stderr "transport.timeout.*phase=registry_reply"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_client-update-no-answer
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_client_alone.sh" --inforepo --service ovr
            --update tests/fixtures/bh2/client-alone/update_time_limit.json
            --against tests/fixtures/bh2/client-alone/smoke-d2-dw.topology.json
            --source-root tests/fixtures/bh2/smoke-d2-dw
            --domain 260 --inforepo-port 12360 --wait 10
            --expect-exit 6 --expect-stderr "phase=update_answer"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  # THE NEVER-STARTED BRANCH OF EXIT 8 (the
  # mode run_scenario.sh --mode unavailable gives a constellation short of one
  # service, pf_e2e_pf002_unavailable): an
  # InfoRepo and the Register alone, so no service is registered and the
  # placement's shortfall is reported -- client.services_unavailable with
  # liveness_excluded=0, exit 8 (the liveness branch is
  # pf_e2e_liveness-excluded).
  add_test(
    NAME pf_e2e_client-services-unavailable
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_client_alone.sh" --inforepo --service reg
            --problem tests/fixtures/bh2/smoke-d2-dw/definition.problem.json
            --source-root tests/fixtures/bh2/smoke-d2-dw
            --domain 260 --inforepo-port 12360 --wait 30
            --expect-exit 8 --expect-stderr "client.services_unavailable.*liveness_excluded=0"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_client-command-no-match pf_e2e_client-update-no-match
                       pf_e2e_client-register-no-reply pf_e2e_client-update-no-answer
                       pf_e2e_client-services-unavailable PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE MID'S INNER TIME CAP.
  # tests/fixtures/bh2/limits-innertime/binding.problem.json: a Dantzig-Wolfe
  # mid (1048) whose master binding declares innerTimeLimitSeconds 2, over a
  # market-split leaf limited to 2 s per solve. The mid files the cap as DIP's
  # TimeLimit at its inner campaign's start; the campaign ends TimeLimit at
  # about 2 s, before its first incumbent, so the mid publishes no column
  # (mid.no_incumbent, the cap named on its failure line) and the root's
  # mid-child policy aborts: exit 9.
  add_test(
    NAME pf_e2e_limits-innertime
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-innertime/binding.problem.json
            --source-root tests/fixtures/bh2/limits-innertime
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-code solver.invalid_result
            --expect-line "rmp2=PF_MID_FAILURE_PUBLISHED .*termination=time_limit inner_time_limit_seconds=2 inner_time_limit_source=binding inner_status=time_limit"
            --expect-line "rmp2=Status += TimeLimit"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_limits-innertime PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE DOCUMENT'S CEILING ON A MID.
  # tests/fixtures/bh2/limits-innertime/document.problem.json: the same tree
  # with execution.timeLimitSeconds 2 and no binding limit. The builder stamps
  # the document's limit on the mid's master too, and the mid caps its inner
  # campaign at that limit less its campaign's elapsed time (about 1.99 s,
  # source document); the campaign ends TimeLimit before its first incumbent,
  # the mid publishes no column (mid.no_incumbent) and the root's mid-child
  # policy aborts: exit 9. An uncapped mid (two 5 s leaf solves) leaves the
  # root alone to end time_limit, exit 10 (measured).
  add_test(
    NAME pf_e2e_limits-innertime-document
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-innertime/document.problem.json
            --source-root tests/fixtures/bh2/limits-innertime
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-code solver.invalid_result
            --expect-line "rmp2=PF_MID_FAILURE_PUBLISHED .*termination=time_limit inner_time_limit_seconds=1.[0-9]+ inner_time_limit_source=document inner_status=time_limit"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_limits-innertime-document PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE MID'S ANSWERS UNDER A TIME CAP,
  # seen live. tests/fixtures/bh2/limits-midanswer: midtrunc-d3's single-block
  # mid (an incumbent after its first inner round) under converged, its leaf
  # slowed to about 2.5 s a solve by a costless dense LP of its own, the mid's
  # innerTimeLimitSeconds 1. The first inner campaign stops after round 1 WITH
  # an incumbent that improves (PF_MID_TRUNCATED_ANSWER ... cause=time_limit,
  # the round filed inexact). Every later inner campaign begins on the columns
  # the mid kept from the ones before it, needs no phase-I round and converges
  # in its one pricing round: the cap is read at a round's end and finds the
  # campaign ended, so the answer is exact (PF_MID_INNER_END ...
  # innerTruncated=0 under the same 1 s cap) and the root ends optimal 3.0,
  # exit 0. The other time-cap fixtures cap before an incumbent only.
  add_test(
    NAME pf_e2e_limits-innertime-truncated
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-midanswer/definition.problem.json
            --source-root tests/fixtures/bh2/limits-midanswer
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-status optimal
            --expect-line "rmp2=PF_MID_TRUNCATED_ANSWER iter=2 .*cause=time_limit"
            --expect-line "rmp2=PF_MID_INNER_END iter=2 .*innerTruncated=1 inner_time_limit_seconds=1 inner_time_limit_source=binding inner_status=time_limit"
            --expect-line "rmp2=PF_MID_INNER_END iter=[0-9]+ .*innerTruncated=0 inner_time_limit_seconds=1 inner_time_limit_source=binding"
            # the oracle is the fixture's hand optimum, 3, and the objective is 3; the bound, 1e-12 below it, is the
            # root's own node bound, published in place of the search's global bound (PF_TRUE_BOUND). The mid's
            # proven replies carry bounds equal to their points: the proof's allowance accepts nothing here
            # (allowance_accepted=0 on the root's campaign record).
            --expect 3 --expect-bound 2.999999999999
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_limits-innertime-truncated PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE MID'S TIME-LIMITED best_effort ANSWER. tests/fixtures/bh2/limits-midanswer as above, with the mid's warm start off
  # (pf.oracle.mid_warm=off): every inner campaign starts cold, so the 1 s cap cuts one after its first round with an
  # incumbent that does not improve the parent (priced at or above alpha's floor), and the mid answers that incumbent as
  # its best within the cap. The root's closing claim for the block is best_effort and the campaign ends feasible.
  add_test(
    NAME pf_e2e_limits-innertime-besteffort
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-midanswer/definition.problem.json
            --source-root tests/fixtures/bh2/limits-midanswer
            --domain 260 --inforepo-port 12360 --timeout 120
            --key pf.oracle.mid_warm=off
            --expect-status feasible
            --expect-line "rmp2=PF_MID_TIME_LIMITED_ANSWER iter=[0-9]+ .*cause=time_limit token=best_effort"
            # the block named, the word unproven, no bound published, the exit of a feasible campaign
            --expect-line "rmp=event=closing_claim_best_effort. round=[0-9]+. block=0. subproblem_service_id=1048. claims=[0-9]+. token=best_effort"
            --expect-line "app=  proofStatus   = unproven"
            --expect-line "app=  bestBound     = none"
            --expect-bound -
            --expect-app-exit 10
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_limits-innertime-besteffort PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # A RESOURCE CHILD'S REPLY LIMIT.
  # tests/fixtures/bh2/limits-reply-resource: smoke-d2-ben with resource child
  # A made slow (a dense LP of its own: about 15 s cold) and
  # replyTimeoutSeconds 3 on its binding. The limit is mirrored on the
  # resource root as a price child's is, and the Benders response wait reads
  # it: the wait=resource deadline record ends limit_seconds=3;
  # limit_source=binding, the child is timed out at 3 s, and the resource
  # failure rule aborts: transport.timeout, exit 9. (The highs engine lane
  # above also asserts the derived bound: no reply limit declared, so the
  # root waits the leaf's 2 s plus one margin of its 120 s window, 14 s.)
  add_test(
    NAME pf_e2e_limits-reply-resource
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-reply-resource/definition.problem.json
            --source-root tests/fixtures/bh2/limits-reply-resource
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-code transport.timeout
            --expect-record transport.timeout@subproblem:20048
            --expect-line "rmp=bound_seconds=3. wait=resource.*limit_seconds=3. limit_source=binding"
            --expect-line "rmp=PF_RESOURCE_TIMEOUT: subproblem service 20048 did not answer round 1 within 3s. limit_seconds=3 limit_source=binding"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_limits-reply-resource PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # THE RESOURCE PATH'S CUTS AND END WORDS, each on a toy document of one
  # resource root and one resource leaf (tests/fixtures/bh2/<name>/README says
  # what each shows):
  #   capbound-ben     a recourse column capped by its BOUND: the feasibility
  #                    cut counts the cap -- optimal 3.5 (a cut that counted
  #                    the row alone ends optimal 5); the monolith agrees
  #   linkcost-ben     the leaf's model charges the allocated column: the
  #                    optimality cut counts that cost -- optimal 12; the
  #                    monolith agrees
  #   thetaweight-ben  the epigraph weighted 1000: a recourse of 5e-7 is
  #                    inside the loop's tolerance, the loop stops at
  #                    0.0005 over the bound 0 (the optimum is 0.00005),
  #                    and the envelope says feasible (status_by=gap)
  #   relaxunb-ben     the first cut master is unbounded while the problem is
  #                    not (optimum -4): the envelope says unknown, never
  #                    unbounded
  add_test(
    NAME pf_e2e_resource-capbound
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/capbound-ben/definition.problem.json
            --source-root tests/fixtures/bh2/capbound-ben
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-status optimal --expect 3.5 --agree
            # the bound three units in its last place below the oracle's 3.5: the resource master's
            # bound from its cuts, in floating point
            --expect-bound 3.4999999999999987
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_resource-linkcost
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/linkcost-ben/definition.problem.json
            --source-root tests/fixtures/bh2/linkcost-ben
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-status optimal --expect 12 --agree
            --expect-bound 12.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_resource-thetaweight
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/thetaweight-ben/definition.problem.json
            --source-root tests/fixtures/bh2/thetaweight-ben
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-status feasible --expect-incumbent 0.0005
            --expect-line "rmp=PF_STATUS_OBEYS_GAP event=proof_withheld .*paradigm=resource status_by=gap"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(
    NAME pf_e2e_resource-relaxunb
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/relaxunb-ben/definition.problem.json
            --source-root tests/fixtures/bh2/relaxunb-ben
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-status unknown
            --expect-line "rmp=PF_CONTRACT_HONEST_END event=relaxation_unbounded"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  # A resource leaf whose linking column's authored domain [0, 1] is narrower than the master's y in [0, 10]: the
  # second allocation lies outside it, the leaf refuses it by name and the campaign ends in error, never optimal on
  # a widened model.
  add_test(
    NAME pf_e2e_resource-outside-domain
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/cross_component/allocation_outside_child_domain/definition.problem.json
            --source-root tests/fixtures/cross_component/allocation_outside_child_domain
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-status error
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_resource-capbound pf_e2e_resource-linkcost pf_e2e_resource-thetaweight
                       pf_e2e_resource-relaxunb pf_e2e_resource-outside-domain PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # A RESOURCE CHILD'S ENGINE LIMIT.
  # tests/fixtures/bh2/limits-reply-resource/engine_round2.problem.json: the
  # same tree with resource child A on highs and engineTimeLimitSeconds 8 on
  # its binding, no reply limit. The child reads the limit beside its engine
  # name and hands it to its recourse solve: round 1's infeasibility proof
  # (about 4 s) completes and cuts; round 2's optimal solve (about 14 s) stops
  # at 8 s with no proven optimum, so no cut is sent -- a failed solve,
  # termination=time_limit with the limit on its record -- and the resource
  # master's policy aborts: solver.invalid_result, exit 9. The master's
  # response wait is derived from the child's limit, 8 + 12 (one margin of
  # the 120 s window). A child that solves unlimited ends the
  # campaign optimal 33291.72 on the knob's wait.
  add_test(
    NAME pf_e2e_limits-engine-resource
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-reply-resource/engine_round2.problem.json
            --source-root tests/fixtures/bh2/limits-reply-resource
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-code solver.invalid_result
            --expect-record solver.invalid_result@subproblem:20048
            --expect-line "sub1=engine=highs. termination=time_limit. limit_seconds=8. limit_source=binding"
            --expect-line "rmp=bound_seconds=20. wait=resource.*limit_seconds=20. limit_source=derived"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_limits-engine-resource PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # CLP'S OWN CONTAINER STOPS AT ITS
  # LIMIT. tests/fixtures/bh2/limits-reply-resource/engine_clp.problem.json:
  # resource child A on clp (its recourse model is clp's own container) with
  # engineTimeLimitSeconds 2. A limit set only on a copy of another engine's
  # container leaves the solve unlimited (measured: about 15 s, the master
  # giving up at its derived 14 s, transport.timeout, exit 9). The
  # solve stops at about 2 s with no proven optimum -- termination=time_limit,
  # no cut -- and the resource master's policy aborts: solver.invalid_result,
  # exit 9.
  add_test(
    NAME pf_e2e_limits-engine-resource-clp
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-reply-resource/engine_clp.problem.json
            --source-root tests/fixtures/bh2/limits-reply-resource
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-code solver.invalid_result
            --expect-record solver.invalid_result@subproblem:20048
            --expect-line "sub1=engine=clp. termination=time_limit. limit_seconds=2. limit_source=binding"
            --expect-line "rmp=bound_seconds=14. wait=resource.*limit_seconds=14. limit_source=derived"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_limits-engine-resource-clp PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)

  # AN UNFINISHED INFEASIBILITY PROOF
  # IS NOT A PROOF. tests/fixtures/bh2/limits-reply-resource/engine.problem.json:
  # resource child A on highs with engineTimeLimitSeconds 2, whose round-1
  # infeasibility proof takes about 4 s. HiGHS 1.15.1's LP verb, stopped by the
  # limit inside the proof, answers kInfeasible with no dual ray at about 2.3 s;
  # the wrapper files it as a time-limited LP, not primal_infeasible ("no
  # usable Farkas ray"): status unknown, termination=time_limit, no cut, the
  # master's abort, exit 9.
  add_test(
    NAME pf_e2e_limits-engine-resource-unproven
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem tests/fixtures/bh2/limits-reply-resource/engine.problem.json
            --source-root tests/fixtures/bh2/limits-reply-resource
            --domain 260 --inforepo-port 12360 --timeout 120
            --expect-code solver.invalid_result
            --expect-record solver.invalid_result@subproblem:20048
            --expect-line "sub1=engine=highs. role=resource_subproblem_lp. ms=2[0-9][0-9][0-9]([.][0-9]+)?. status=unknown"
            --expect-line "sub1=engine=highs. termination=time_limit. limit_seconds=2. limit_source=binding"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_limits-engine-resource-unproven PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 900)
endif()

# ---------------------------------------------------------------------------
# Registration Service schema and structured-query tests (PF_BUILD_REGDB_TESTS)
# ---------------------------------------------------------------------------
if(PF_BUILD_REGDB_TESTS)
  enable_testing()

  add_executable(pf_ServicesRepoSchemaTests
    tests/unit/pf_ServicesRepo_Schema_Tests.cpp
    pf_RegistryQueryHandler.cpp
    pf_Service.cpp
    pf_ServicesRepo.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_ServicesRepoSchemaTests Messenger.idl)
  pf_common_target_setup(pf_ServicesRepoSchemaTests)
  target_link_libraries(pf_ServicesRepoSchemaTests PRIVATE pf_problem_input)
  target_compile_definitions(
    pf_ServicesRepoSchemaTests
    PRIVATE PF_REGDB_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  )

  add_test(NAME pf_regdb_schema COMMAND pf_ServicesRepoSchemaTests)
  set_tests_properties(pf_regdb_schema PROPERTIES
    LABELS "unit;fast;public"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
  )
endif()

#-----------------------------------------------------------------------------
# Fault-injection tools (PF_BUILD_TEST_TOOLS)
#
# Off by default, for the same reason the unit tests are: a default configure
# must produce byte-identical service binaries and nothing else. These targets
# exist only to drive the end-to-end harness's negative paths.
#
#   cmake -S . -B build-tools -DPF_BUILD_TEST_TOOLS=ON
#-----------------------------------------------------------------------------
option(PF_BUILD_TEST_TOOLS "Build PlasticFog end-to-end fault-injection tools" OFF)
if(PF_BUILD_TEST_TOOLS)

  # A SUBPROB_SOLUTION publisher and nothing more. The source list is the
  # transitive closure that pf_SubprobSolution.h drags in (the module headers
  # pull the graph and data-collection types), derived from the linker rather than
  # guessed, exactly as the pf_Graph_Tests list above is.
  add_executable(pf_InjectStaleCosts
    tests/tools/pf_InjectStaleCosts.cpp
    pf_Command.cpp
    pf_Commands.cpp
    pf_SubprobSolution.cpp
    pf_SubprobSolution_Writer.cpp
    pf_DataCollection_Module.cpp
    pf_Domain.cpp
    pf_Graph.cpp
    pf_GraphMap.cpp
    pf_Participant.cpp
    pf_PhysicalNode_Module.cpp
    pf_Publisher.cpp
    pf_Rmp_Module.cpp
    pf_ServiceId_Manager.cpp
    pf_Subprob_Module.cpp
    pf_Topic.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_InjectStaleCosts Messenger.idl)
  pf_common_target_setup(pf_InjectStaleCosts)
  # The tool's own source lives under tests/tools/, so the repo root has to be
  # on the include path explicitly; every other target's sources are in it.
  target_include_directories(pf_InjectStaleCosts PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

  # A PF_SERVICE_STATUS publisher and nothing more -- N
  # records from a service that is nobody's child, broadcast, so an idle
  # master's child-status reader takes every one (tests/tools/status_flood/).
  add_executable(pf_StatusFlood
    tests/tools/status_flood/pf_StatusFlood.cpp
    pf_ServiceStatus_Writer.cpp
    pf_Domain.cpp
    pf_Participant.cpp
    pf_Publisher.cpp
    pf_ServiceId_Manager.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_StatusFlood Messenger.idl)
  pf_common_target_setup(pf_StatusFlood)
  target_include_directories(pf_StatusFlood PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

  # pf_InjectStaleCosts's sibling for
  # the RESOURCE path -- RESOURCE_ALLOCATION samples on one routing key with
  # the iteration counts given (0xffffffff then 1 by default, the IDL's
  # wrap), each a valid pf.allocation.v1 payload, the master's allocation
  # writer QoS; the lane pf_e2e_fi_resource_wrap runs it between two pf004b
  # campaigns (tests/e2e/run_resource.sh --allocation-wrap). Its link list is
  # pf_MidResourceFace_Tests' allocation-writer slice.
  add_executable(pf_InjectAllocation
    tests/tools/pf_InjectAllocation.cpp
    pf_ResourceAllocation_Writer.cpp
    pf_ResourceEnvelope_Types.cpp
    pf_Json.cpp
    pf_Hash.cpp
    pf_Domain.cpp
    pf_Participant.cpp
    pf_Publisher.cpp
    pf_ServiceId_Manager.cpp
    pf_Topic.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_InjectAllocation Messenger.idl)
  pf_common_target_setup(pf_InjectAllocation)
  target_include_directories(pf_InjectAllocation PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
endif()

#
# The reply-table unit test. pf_ReplyTable depends on pf_Globals.h, pf_SyncGate.h
# and pf_Utilize_SubprobSolution.h's plain-struct pf_ExpectedReply -- the standard
# library and nothing else -- so, like the failure-policy table above, it is cheap
# enough to run on every configure.
#
# It exists for the searchNodeId reservation of the wire rename: the
# reservation's safety claim is that a constant reserved field cannot create a new
# failure mode, and that is a claim about the routing decision, so it is asserted
# rather than assumed. See docs/design/wire_rename_and_reservation.md section (d).
if(PF_BUILD_UNIT_TESTS)

  add_executable(pf_ReplyTable_Tests
    tests/unit/pf_ReplyTable_Tests.cpp
    pf_ReplyTable.cpp
  )
  target_compile_features(pf_ReplyTable_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ReplyTable_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

  add_test(NAME pf_ReplyTable COMMAND pf_ReplyTable_Tests)
  set_tests_properties(pf_ReplyTable PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_EchoGuardKeyNamesTheCampaign COMMAND pf_ReplyTable_Tests echo_campaign)
  set_tests_properties(pf_EchoGuardKeyNamesTheCampaign PROPERTIES LABELS "unit;fast;public")
  # A request armed with a deadline of its own is answered only before it; requests sent together before any reply is
  # awaited (a node's leaf children asked to confirm, pf_ConfirmTogether.h) are each awaited to their own limit.
  add_test(NAME pf_AReplyAfterItsRequestsOwnDeadlineIsRefused COMMAND pf_ReplyTable_Tests own_deadline)
  add_test(NAME pf_LeavesAskedTogetherAreEachAwaitedToTheirOwnLimit COMMAND pf_ReplyTable_Tests together)
  set_tests_properties(pf_AReplyAfterItsRequestsOwnDeadlineIsRefused pf_LeavesAskedTogetherAreEachAwaitedToTheirOwnLimit
    PROPERTIES LABELS "unit;fast;public")

  # The MID objective-injection core (D8). pf_MidPricing is deliberately free
  # of DDS and of pf_DecompApp -- pf_DecompApp.h reaches pf_RmpService_Solver_
  # Manager.h and through it the generated wire types -- so this target links
  # DIP/COIN-OR and nothing else. That is what makes the injection arithmetic
  # checkable against a hand computation without standing up a constellation,
  # which is the whole reason the file is separate. See pf_MidPricing.h.
  #
  # The fixture directory is passed as an argument rather than assumed from a
  # working directory, so the test is invariant to where CTest launches it.
  add_executable(pf_MidPricing_Tests
    tests/unit/pf_MidPricing_Tests.cpp
    pf_MidPricing.cpp
  )
  target_compile_features(pf_MidPricing_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_MidPricing_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
  )
  target_link_libraries(pf_MidPricing_Tests PRIVATE ${coinor_rmp_libs})

  add_test(NAME pf_MidPricing
           COMMAND pf_MidPricing_Tests
                   ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/pf003m)
  set_tests_properties(pf_MidPricing PROPERTIES LABELS "unit;fast;public")
  # Two rules of the DDS-free campaign, each a named test: its answer is keyed
  # on the interface it is given, never on the names that arrived; and its
  # result says how the search ended.
  add_test(NAME pf_MidCoreProjectsOnInterface
           COMMAND pf_MidPricing_Tests
                   ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/pf003m interface)
  set_tests_properties(pf_MidCoreProjectsOnInterface PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_MidCoreSaysHowItEnded
           COMMAND pf_MidPricing_Tests
                   ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/pf003m exit)
  set_tests_properties(pf_MidCoreSaysHowItEnded PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_StampedIterationBoundIsDigits
           COMMAND pf_MidPricing_Tests
                   ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/pf003m bound_digits)
  set_tests_properties(pf_StampedIterationBoundIsDigits PROPERTIES LABELS "unit;fast;public")

  # THE MATH GATE for the resource-directed binding.
  #
  # Same shape and same reason as pf_MidPricing_Tests above, and the reason is
  # stronger for cuts than it is for columns: a suboptimal column merely
  # wastes a round, while a wrong CUT is adopted as a constraint and produces a
  # different, confidently reported optimum.  So the arithmetic is checked
  # against the hand computation in docs/design/benders_cut_algebra.md before
  # any service wiring exists, in a target that links COIN-OR and nothing else.
  #
  # It links Clp as well as the pure arithmetic because the ORIENTATION of a
  # solver's Farkas rays and row duals is the one thing no derivation settles --
  # it has to be measured, and it is measured here against the same
  # hand-computed numbers.
  # The attribute reader and the .tbl alias table -- the one link in the
  # chain between a document and a running solver that has no other witness.
  # No solver and no DDS: pf_ResourceDrive maps STRINGS to STRUCTS, which is
  # exactly why it is its own translation unit.
  add_executable(pf_ResourceDrive_Tests
    tests/unit/pf_ResourceDrive_Tests.cpp
    pf_ResourceDrive.cpp
  )
  target_compile_features(pf_ResourceDrive_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ResourceDrive_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pf_ResourceDrive COMMAND pf_ResourceDrive_Tests)
  set_tests_properties(pf_ResourceDrive PROPERTIES LABELS "unit;fast;public")

  add_executable(pf_BendersCuts_Tests
    tests/unit/pf_BendersCuts_Tests.cpp
    pf_BendersCuts.cpp
    pf_ResourceEnvelope_Types.cpp
    pf_Json.cpp
    pf_Hash.cpp
  )
  target_compile_features(pf_BendersCuts_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_BendersCuts_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
  )
  # OsiClp is NOT in coinor_rmp_libs -- the price path reaches Clp only through
  # DIP -- and this target calls OsiClpSolverInterface directly, so it is named
  # here rather than added to the shared variable, which the price services and
  # their link lines depend on staying exactly as it is.
  target_link_libraries(pf_BendersCuts_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
  )

  add_test(NAME pf_BendersCuts COMMAND pf_BendersCuts_Tests)
  set_tests_properties(pf_BendersCuts PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_AllocationOutsideTheDomainIsRefused COMMAND pf_BendersCuts_Tests allocated_domain)
  set_tests_properties(pf_AllocationOutsideTheDomainIsRefused PROPERTIES LABELS "unit;fast;public")
  # An allocation one rounding past its bound is at it: the engines' stated primal tolerance.
  add_test(NAME pf_AllocationOneRoundingPastItsBoundIsAtIt COMMAND pf_BendersCuts_Tests allocation_snap)
  set_tests_properties(pf_AllocationOneRoundingPastItsBoundIsAtIt PROPERTIES LABELS "unit;fast;public")
  # A free recourse column takes its cut term at the bound its rows imply over the coupling columns' declared bounds.
  add_test(NAME pf_FreeRecourseColumnGetsItsCut COMMAND pf_BendersCuts_Tests free_column)
  set_tests_properties(pf_FreeRecourseColumnGetsItsCut PROPERTIES LABELS "unit;fast;public")
  # An optimality cut's duals are judged against the rows' senses as a ray is: noise clamped, a wrong sign no cut.
  add_test(NAME pf_OptimalityCutJudgesTheRowsSenses COMMAND pf_BendersCuts_Tests row_signs)
  set_tests_properties(pf_OptimalityCutJudgesTheRowsSenses PROPERTIES LABELS "unit;fast;public")
  # A ray is oriented by what it certifies after its row signs are judged: a multiplier material in one orientation and
  # noise in the other leaves the other orientation's clamped certificate.
  add_test(NAME pf_RayIsOrientedAfterItsRowSignClamp COMMAND pf_BendersCuts_Tests clamp_then_orient)
  set_tests_properties(pf_RayIsOrientedAfterItsRowSignClamp PROPERTIES LABELS "unit;fast;public")
  # A cut's stored row, rounded once per coefficient, holds over the linking columns' declared bounds: the right-hand
  # side lowered, a coefficient moved to its column's bounded side, a free column's inexact coefficient refused.
  # The objective's floor over a column box is never above the box's true minimum.
  add_test(NAME pf_RecourseFloorIsRoundedDown COMMAND pf_BendersCuts_Tests floor_rounded_down)
  set_tests_properties(pf_RecourseFloorIsRoundedDown PROPERTIES LABELS "unit;fast;public")
  # each term's bound from its cost's sign: a negative cost whose two rounded products tie takes the upper bound
  add_test(NAME pf_RecourseFloorTakesEachBoundFromItsCost COMMAND pf_BendersCuts_Tests floor_by_cost_sign)
  set_tests_properties(pf_RecourseFloorTakesEachBoundFromItsCost PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_StoredCutRowHoldsOverTheDeclaredDomain COMMAND pf_BendersCuts_Tests stored_row)
  set_tests_properties(pf_StoredCutRowHoldsOverTheDeclaredDomain PROPERTIES LABELS "unit;fast;public")
  # A linear model's row duals bound it from below; a round's optimality cuts are summed into a row that holds over
  # the master's declared bounds; the objective's constant is formed with its error and a cut comes down by it.
  foreach(pf_cut_rule
      "pf_ModelDualBoundIsALowerBound:dual_bound"
      "pf_SumOfCutsHoldsOverTheDeclaredDomain:sum_of_cuts"
      "pf_ObjectiveConstantCarriesItsError:objective_constant")
    string(REPLACE ":" ";" pf_cut_pair "${pf_cut_rule}")
    list(GET pf_cut_pair 0 pf_cut_name)
    list(GET pf_cut_pair 1 pf_cut_case)
    add_test(NAME ${pf_cut_name} COMMAND pf_BendersCuts_Tests ${pf_cut_case})
    set_tests_properties(${pf_cut_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()
  # A line a service writes to its standard output or error is formed whole and written with one insertion.
  add_test(NAME pf_EveryServiceLineIsOneWrite
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_OneWritePerLine_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_EveryServiceLineIsOneWrite PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # The repository carries its license, and nothing that no build, test or service uses.
  add_test(NAME pf_TreeCarriesItsLicense
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_TreeContents_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}" license)
  set_tests_properties(pf_TreeCarriesItsLicense PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  add_test(NAME pf_TreeCarriesNothingItDoesNotUse
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_TreeContents_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}" unused)
  set_tests_properties(pf_TreeCarriesNothingItDoesNotUse PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # After the point of no return the process ends with the code it is ending with, whatever the vendor's shutdown does.
  add_executable(pf_ExitGuard_Tests tests/unit/pf_ExitGuard_Tests.cpp)
  target_compile_features(pf_ExitGuard_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ExitGuard_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  foreach(pf_exit_rule
      "pf_ExitAfterTheDepartureKeepsItsCodeOnASignal:segv"
      "pf_ExitAfterTheDepartureKeepsItsCodeOnAnAbort:abort"
      "pf_VendorShutdownEndsAtItsLimit:hang"
      "pf_VendorShutdownThatReturnsIsNamed:completed"
      "pf_StaticDestructionAfterTheShutdownKeepsTheCode:after"
      "pf_AHangAfterTheShutdownEndsAtItsLimit:after_hang"
      "pf_VendorShutdownThatThrowsIsNamed:exception")
    string(REPLACE ":" ";" pf_exit_pair "${pf_exit_rule}")
    list(GET pf_exit_pair 0 pf_exit_name)
    list(GET pf_exit_pair 1 pf_exit_case)
    add_test(NAME ${pf_exit_name} COMMAND pf_ExitGuard_Tests ${pf_exit_case})
    set_tests_properties(${pf_exit_name} PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)
  endforeach()
  # A constraint set with no integer columns gives no integer marks, never the address of an element it does not have.
  add_executable(pf_IntegerMark_Tests tests/unit/pf_IntegerMark_Tests.cpp)
  target_compile_features(pf_IntegerMark_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_IntegerMark_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${COIN_OR_INCLUDE_DIR})
  target_link_libraries(pf_IntegerMark_Tests PRIVATE ${coinor_rmp_libs})
  add_test(NAME pf_IntegerMarksOfAnUnmarkedSetAreNone COMMAND pf_IntegerMark_Tests)
  set_tests_properties(pf_IntegerMarksOfAnUnmarkedSetAreNone PROPERTIES LABELS "unit;fast;public")
  # Four rules of the cut layer, each failing its case when it is taken out: the enclosure's error bound, a product's
  # rounding error in the exact sum, a multiplier lowered never past zero, the Farkas program's margin.
  add_executable(pf_CutLayerWeakPoints_Tests
    tests/unit/pf_CutLayerWeakPoints_Tests.cpp
    pf_BendersCuts.cpp
    pf_ResourceEnvelope_Types.cpp
    pf_Json.cpp
    pf_Hash.cpp
  )
  target_compile_features(pf_CutLayerWeakPoints_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_CutLayerWeakPoints_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${COIN_OR_INCLUDE_DIR})
  target_link_libraries(pf_CutLayerWeakPoints_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
  )
  foreach(pf_cut_rule bound product lowering margin)
    add_test(NAME pf_CutLayerRule_${pf_cut_rule} COMMAND pf_CutLayerWeakPoints_Tests ${pf_cut_rule})
    set_tests_properties(pf_CutLayerRule_${pf_cut_rule} PROPERTIES LABELS "unit;fast;public")
  endforeach()
  # Every nonzero column weight takes its bound in a cut's support, at every magnitude: the functions, compiled.
  add_test(NAME pf_BendersSupportKeepsEveryWeight
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_BendersSupportKeepsEveryWeight_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_BendersSupportKeepsEveryWeight PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)
  add_test(NAME pf_BendersSupportAtEveryMagnitude
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_BendersSupportAtEveryMagnitude_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_BendersSupportAtEveryMagnitude PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)

  # The cut algebra against an enumeration of every allocation of a small
  # linking system: each optimality cut at or below the recourse everywhere,
  # each feasibility row rejecting only infeasible allocations.
  add_executable(pf_BendersAllocationEnumeration_Tests
    tests/unit/pf_BendersAllocationEnumeration_Tests.cpp
    pf_BendersCuts.cpp
    pf_ResourceEnvelope_Types.cpp
    pf_Json.cpp
    pf_Hash.cpp
  )
  target_compile_features(pf_BendersAllocationEnumeration_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_BendersAllocationEnumeration_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
  )
  target_link_libraries(pf_BendersAllocationEnumeration_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
  )
  add_test(NAME pf_BendersCutsHoldAtEveryAllocation COMMAND pf_BendersAllocationEnumeration_Tests)
  set_tests_properties(pf_BendersCutsHoldAtEveryAllocation PROPERTIES LABELS "unit;fast;public")

  # The dense point check's integrality test on integers every double represents exactly (2^52 + 1).
  add_executable(pf_PointIntegrality_Tests tests/unit/pf_PointIntegrality_Tests.cpp)
  target_compile_features(pf_PointIntegrality_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_PointIntegrality_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
  )
  target_link_libraries(pf_PointIntegrality_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
  )
  add_test(NAME pf_LargeIntegerIsIntegral COMMAND pf_PointIntegrality_Tests)
  set_tests_properties(pf_LargeIntegerIsIntegral PROPERTIES LABELS "unit;fast;public")

  # Rules of the resource path's cuts, each a named test on the product's own
  # builders over a model Clp solves: a cut is valid for every allocation only
  # with the recourse columns' bounds and the allocated column's cost counted.
  add_executable(pf_ResourceRules_Tests
    tests/unit/pf_ResourceRules_Tests.cpp
    pf_BendersCuts.cpp
    pf_ResourceEnvelope_Types.cpp
    pf_Json.cpp
    pf_Hash.cpp
  )
  target_compile_features(pf_ResourceRules_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ResourceRules_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
  )
  target_link_libraries(pf_ResourceRules_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
  )
  foreach(pf_resource_rule
          "pf_FarkasCutCountsRecourseBounds=farkas_bounds"
          "pf_OptimalityCutCountsRecourseBounds=cut_bounds"
          "pf_CutComparisonNeedsItsReference=cut_reference_missing"
          "pf_OptimalityCutCountsAllocatedCost=cut_cost"
          "pf_ResourceStatusObeysGap=end_gap"
          "pf_ResourceBudgetEndWithoutEvidenceIsUnknown=end_budget"
          "pf_UnboundedCutMasterProvesNothing=end_unbounded"
          "pf_OptimalityCutIsValidatedAsItIsAggregated=cut_shape"
          "pf_AggregateNeedsEveryChildsTerm=aggregate_terms"
          "pf_ParentIncumbentAddsChildsPointCost=answer_cost")
    string(REPLACE "=" ";" pf_resource_rule_pair "${pf_resource_rule}")
    list(GET pf_resource_rule_pair 0 pf_resource_rule_name)
    list(GET pf_resource_rule_pair 1 pf_resource_rule_case)
    add_test(NAME ${pf_resource_rule_name} COMMAND pf_ResourceRules_Tests ${pf_resource_rule_case})
    set_tests_properties(${pf_resource_rule_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  # A feasibility cut is installed only on a certificate, delivered or
  # constructed, and an optimality cut only on duals proven feasible: the
  # enclosed sums and their sign proofs, the install test's own error, the
  # duals' repair by rows, the inputs a certificate needs, and the Farkas
  # program solved on a fresh Clp instance where the delivered ray certifies
  # nothing.
  add_executable(pf_FarkasCertificate_Tests
    tests/unit/pf_FarkasCertificate_Tests.cpp
    pf_BendersCuts.cpp
    pf_ResourceEnvelope_Types.cpp
    pf_Json.cpp
    pf_Hash.cpp
  )
  target_compile_features(pf_FarkasCertificate_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_FarkasCertificate_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
  )
  target_link_libraries(pf_FarkasCertificate_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
  )
  foreach(pf_certificate_rule
          "pf_CertificateIsConstructedWhenTheRayHasNone=constructed"
          "pf_CertifyingRayIsUsedAsDelivered=received"
          "pf_ResidueWeightOnAnUnboundedColumnIsNoCertificate=residue_sign"
          "pf_MaterialWeightIsRefusedThenConstructed=material"
          "pf_NoPositiveFarkasProgramIsNoCertificate=not_positive"
          "pf_TinyWeightOnAnUnboundedColumnIsReal=tiny_unbounded"
          "pf_FiniteBoundSupportIsAnUpperBound=enclosed_support"
          "pf_UnprovenDualsAreRepairedByRaisingARow=dual_repair"
          "pf_UnprovenDualsAreRepairedByLoweringARow=dual_lowered"
          "pf_UnrepairableDualsRefuseTheOptimalityCut=dual_refused"
          "pf_InstallTestCountsTheFormationError=formation_error"
          "pf_FarkasProgramSupportIsFreeInSign=program_free_support"
          "pf_FarkasProgramFreeColumnHasNoWeight=program_free_column"
          "pf_ConstructedCutUsesTheOriginalRhs=program_original_b"
          "pf_FarkasProgramObjectiveIsTheInstallMargin=program_margin"
          "pf_FarkasProgramCertifiesThroughAnEqualityRow=program_equality"
          "pf_CertificateByExactCancellationIsConstructed=margin_free"
          "pf_ConstructionRunsUnderTheRequestsLimit=construction_limit"
          "pf_CertificateRequiresKnownRowSenses=senses"
          "pf_NRowMultiplierIsZeroBeforeNormalizing=n_multiplier"
          "pf_CertificateRequiresTheAllocationItUses=allocation_complete"
          "pf_OverflowedSupportRefusesTheRay=overflow"
          "pf_UnderflowedMultiplierRefusesTheRay=underflow")
    string(REPLACE "=" ";" pf_certificate_rule_pair "${pf_certificate_rule}")
    list(GET pf_certificate_rule_pair 0 pf_certificate_rule_name)
    list(GET pf_certificate_rule_pair 1 pf_certificate_rule_case)
    add_test(NAME ${pf_certificate_rule_name} COMMAND pf_FarkasCertificate_Tests ${pf_certificate_rule_case})
    set_tests_properties(${pf_certificate_rule_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  # THE LOOP, proven without a constellation.
  #
  # pf_BendersCuts_Tests proves the cut arithmetic; this proves what the
  # arithmetic is FOR -- that the loop installs the right cuts, keeps honest
  # bounds and converges to a hand-computed optimum.  It is possible only
  # because pf_BendersMaster takes publish/collect sinks rather than reaching
  # for DDS itself, which is the same separation that makes pf_MidPricing
  # checkable.  The children are real Clp recourse LPs solved in
  # process through the same pf_BendersCuts entry points the subproblem
  # service uses, so everything but the transport is exercised here.
  add_executable(pf_BendersMaster_Tests
    tests/unit/pf_BendersMaster_Tests.cpp
    pf_BendersMaster.cpp
    pf_BendersCuts.cpp
    pf_ResourceEnvelope_Types.cpp
    pf_Results_Types.cpp
    pf_Json.cpp
    pf_Hash.cpp
  )
  target_compile_features(pf_BendersMaster_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_BendersMaster_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
  )
  target_link_libraries(pf_BendersMaster_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
      ${COIN_OR_LIB_DIR}/libCgl.so
      ${COIN_OR_LIB_DIR}/libOsi.so
  )

  add_test(NAME pf_BendersMaster COMMAND pf_BendersMaster_Tests)
  set_tests_properties(pf_BendersMaster PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_EpigraphCeilingRefusesAnOverCostPoint COMMAND pf_BendersMaster_Tests epigraph_ceiling)
  set_tests_properties(pf_EpigraphCeilingRefusesAnOverCostPoint PROPERTIES LABELS "unit;fast;public")
  # A master's solution taken to its bounds by the engines' stated tolerance is the point it sends, checks and publishes.
  # Children's costs of opposite sign keep a small one in the master's total; an epigraph floor the guard accepts
  # above the children's floor is carried into the bound's error, so the word follows it.
  add_test(NAME pf_CancellingChildCostsKeepTheSmallOne COMMAND pf_BendersMaster_Tests cancelling_costs)
  set_tests_properties(pf_CancellingChildCostsKeepTheSmallOne PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_AcceptedFloorExcessReachesTheWord COMMAND pf_BendersMaster_Tests floor_excess)
  set_tests_properties(pf_AcceptedFloorExcessReachesTheWord PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_SnappedMasterPointIsThePlan COMMAND pf_BendersMaster_Tests snapped_plan)
  set_tests_properties(pf_SnappedMasterPointIsThePlan PROPERTIES LABELS "unit;fast;public")
  # The resource master's bound stands under the plan it publishes; the plan meets every master row; the integer
  # master's engine solves a thousand times tighter than the loop; a row is read through cancellation; two children's
  # cuts are summed into a row that keeps their cost.
  foreach(pf_plan_rule
      "pf_MasterBoundStandsUnderItsPlan:plan_bound_word"
      "pf_IntegerMasterEngineIsTighterThanTheLoop:engine_tolerance"
      "pf_MasterPlanMeetsEveryRow:plan_rows"
      "pf_MasterIncumbentRowIsReadThroughCancellation:incumbent_cancellation"
      "pf_TwoChildrensRowKeepsTheirCost:two_children_sum")
    string(REPLACE ":" ";" pf_plan_pair "${pf_plan_rule}")
    list(GET pf_plan_pair 0 pf_plan_name)
    list(GET pf_plan_pair 1 pf_plan_case)
    add_test(NAME ${pf_plan_name} COMMAND pf_BendersMaster_Tests ${pf_plan_case})
    set_tests_properties(${pf_plan_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

endif()

# The MID runtime.  An RMP service that hosts a mid additionally needs the
# face its own PARENT talks to -- the REDUCED_COSTS reader and listener the leaf
# subproblem service already has, the SUBPROB_SOLUTION writer and message type
# the leaf already publishes, and the event queue that keeps the solve off the
# transport thread.  All six are the leaf's translation units, reused
# verbatim; the RMP executable links them too.
#
# pf_MidPricing.cpp carries the D8 injection core.  It is built into its own
# DDS-free unit target too, which is what lets its arithmetic be validated
# against hand computation without a constellation; the service calls
# buildInjectedObjective() from the same file the unit test proves, rather
# than from a second copy of the rule.
# pf_LocalPricing.cpp carries the IN-PROCESS pricing core for a
# block designated placement.local.  Like pf_MidPricing.cpp above it is built
# into its own DDS-free unit target as well, which is what lets its arithmetic
# be checked against a hand computation; the RMP service calls the same file the
# unit test proves rather than a second copy of the rule.  Only the RMP links
# it: a local block is priced in the MASTER's process by definition, so no
# subproblem service has any use for it.
target_sources(pf_RmpService PRIVATE
  pf_LocalPricing.cpp
  pf_MidPricing.cpp
  pf_ReducedCosts_Listener.cpp
  pf_ReducedCosts_Reader.cpp
  pf_SubprobEventQueue.cpp
  pf_SubprobSolution.cpp
  pf_SubprobSolution_Writer.cpp
  pf_Utilize_ReducedCosts.cpp
)

# The control plane.  ONE thin PF_COMMANDS listener/reader pair, linked into
# BOTH the RMP and the subproblem services.
#
# Both need one: a command must reach a paused leaf as well as a paused master.
# The listener's only service-specific state is the id it validates the
# recipient key against, so a second near-identical class would be a copy, not a
# mirror.  It is named for what it does rather than for one of its two callers.
target_sources(pf_RmpService PRIVATE
  pf_Control_Commands_Listener.cpp
  pf_Control_Commands_Reader.cpp
)
target_sources(pf_SubService PRIVATE
  pf_Control_Commands_Listener.cpp
  pf_Control_Commands_Reader.cpp
)

# The CHILD-STATUS reader.  RMP services only -- a leaf has no children to
# hear from, and the subproblem service already publishes on this channel.
#
# This is the input onChildLifecycleStatus() reads.  Without it a paused child
# would cost its parent the full 600-second reply deadline and then be
# misreported as a transport timeout, and the mid relay would have nothing to
# relay.
target_sources(pf_RmpService PRIVATE
  pf_Child_Status_Listener.cpp
)

# The SAME reader, application-side.  `pf_App --update` has to judge
# an update against what the constellation is DOING, and the snapshot on disk
# records only what it is doing when it is written.  A short passive listen on
# PF_SERVICE_STATUS supplies the live half, and this listener already decodes
# exactly the tuple that mapping needs -- so it is linked rather than reimplemented.
target_sources(pf_App PRIVATE
  pf_Child_Status_Listener.cpp
)

# The RESOURCE-DIRECTED binding.
#
# The wire pair is split by DIRECTION, not by service: the master WRITES
# allocations and READS responses, the child does the reverse.  So each service
# gets one writer and one reader/listener pair, and neither carries the half it
# never uses -- which is also what keeps a leaf subproblem service from linking
# the master's cut-installation code.
#
# pf_ResourceEnvelope_Types and pf_BendersCuts are linked into BOTH, because the
# encode/decode and the cut algebra are one implementation shared by the two
# ends.  A second copy of either on one side is exactly how a sign convention
# drifts, which is the failure docs/design/benders_cut_algebra.md exists to
# prevent.
#
# pf_ResourceDrive is in BOTH: it is the DDS-free reader that turns a
# module's boundary attributes into a configuration, and both services have to
# answer "is this a resource run" the same way. One implementation is what makes
# that a fact rather than a coincidence.
target_sources(pf_RmpService PRIVATE
  pf_BendersCuts.cpp
  pf_BendersMaster.cpp
  pf_ResourceDrive.cpp
  pf_ResourceEnvelope_Types.cpp
  pf_ResourceAllocation_Writer.cpp
  pf_ResourceResponse_Listener.cpp
  pf_ResourceResponse_Reader.cpp
  pf_ResponseTable.cpp
  # THE UPWARD RESOURCE FACE. The three files above this comment are the
  # MASTER half of the master/child direction split; these three are the CHILD
  # half, and an RMP service links them because a MID is both. A mid under a
  # resource-directed parent is sent an allocation and answers with a
  # certificate, which is the child half's traffic exactly.
  #
  # This does NOT weaken the rule on what a LEAF must never
  # carry: pf_SubService still links no cut-installation code, and this list
  # gains nothing a master would not have needed anyway. The three classes are
  # taken UNMODIFIED -- pf_ResourceAllocation_Listener already takes a
  # std::function sink rather than a manager pointer, which its own header
  # names as "what lets this class be linked into a target that has no manager
  # at all", and pf_ResourceResponse_Writer is a plain writer wrapper. No
  # extraction, no shared-core surgery: link the leaf's classes and give them a
  # second owner.
  pf_ResourceAllocation_Listener.cpp
  pf_ResourceAllocation_Reader.cpp
  pf_ResourceResponse_Writer.cpp
)
# The OverallProblem service needs only the attribute reader: the distribution
# has to know whether a child is resource-directed to decide what source to
# publish to it, and it must decide that with the SAME predicate the
# two solver managers use.
target_sources(pf_OvrService PRIVATE
  pf_ResourceDrive.cpp
)
target_sources(pf_SubService PRIVATE
  pf_BendersCuts.cpp
  pf_ResourceDrive.cpp
  pf_ResourceEnvelope_Types.cpp
  pf_ResourceAllocation_Listener.cpp
  pf_ResourceAllocation_Reader.cpp
  pf_ResourceResponse_Writer.cpp
)

# OsiClp and Clp are NOT in coinor_rmp_libs / coinor_sub_libs -- the price path
# reaches Clp only through DIP, and the subproblem service linked SYMPHONY
# alone.  The resource path calls OsiClpSolverInterface directly on both sides
# (Clp for the recourse LPs, Cbc through OsiCbc for an integer master), so they
# are named here rather than added to the shared variables, which the price
# services depend on staying exactly as they are.
target_link_libraries(pf_RmpService PRIVATE
  ${COIN_OR_LIB_DIR}/libOsiClp.so
  ${COIN_OR_LIB_DIR}/libClp.so
  ${COIN_OR_LIB_DIR}/libOsi.so
  ${COIN_OR_LIB_DIR}/libCgl.so
)
target_link_libraries(pf_SubService PRIVATE
  ${COIN_OR_LIB_DIR}/libOsiClp.so
  ${COIN_OR_LIB_DIR}/libClp.so
  ${COIN_OR_LIB_DIR}/libCoinUtils.so
  ${COIN_OR_LIB_DIR}/libOsi.so
)

#---------------------------------------------------------------------------
# pf_ProblemGraph_Builder consults pf_ResourceDrive.
#
# The pure-feasibility rule is enforced at two levels, and the two must
# agree about WHAT they are enforcing: the refusal text and the objective-
# statement proxy are spelled ONCE, in pf_ResourceDrive, and read by the
# builder as well as by the RMP solver manager. So every target that compiles
# the builder also needs that unit -- the same "one implementation is what
# makes agreement a fact rather than a coincidence" argument the services'
# block above records.
#---------------------------------------------------------------------------
target_sources(pf_App PRIVATE
  pf_ResourceDrive.cpp
)
if(PF_BUILD_UNIT_TESTS)
  target_sources(pf_VerbAttachment_Tests PRIVATE
    pf_ResourceDrive.cpp
  )

  #-------------------------------------------------------------------------
  # THE REFUSAL INVENTORY.
  #
  # Same toolchain as pf_VerbAttachment_Tests, and for the same reason:
  # pf_ProblemGraph_Builder.cpp pulls in pf_Graph and the module headers, which
  # bring full OpenDDS/ACE and the generated Messenger types. It also links
  # pf_ResourceDrive, because the pure-feasibility rule is spelled there
  # and the inventory asserts its refusal code.
  #-------------------------------------------------------------------------
  add_executable(pf_RefusalInventory_Tests
    tests/unit/pf_RefusalInventory_Tests.cpp
    pf_ProblemGraph_Builder.cpp
    pf_ResourceDrive.cpp
    pf_Graph.cpp
    pf_GraphMap.cpp
    pf_Command.cpp
    pf_Commands.cpp
    pf_DataCollection_Module.cpp
    pf_PhysicalNode_Module.cpp
    pf_Rmp_Module.cpp
    pf_Subprob_Module.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_RefusalInventory_Tests Messenger.idl)
  pf_common_target_setup(pf_RefusalInventory_Tests)
  target_include_directories(pf_RefusalInventory_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_RefusalInventory_Tests PRIVATE pf_problem_input)
  add_test(NAME pf_RefusalInventory COMMAND pf_RefusalInventory_Tests)
  set_tests_properties(pf_RefusalInventory PROPERTIES LABELS "unit;fast;public")

  #-------------------------------------------------------------------------
  # placement.local.
  #
  # Same toolchain and the same source closure as pf_RefusalInventory_Tests,
  # and for the same reason: the case that matters is the GRAPH MARK, so the
  # target has to compile pf_ProblemGraph_Builder.cpp, which pulls in pf_Graph
  # and the module headers and therefore full OpenDDS/ACE and the generated
  # Messenger types. pf_ResourceDrive.cpp and pf_ZimplStaging.cpp come with it
  # as the builder's own link closure -- the recourse-promotion refusal text and
  # the stub/declared-name readers -- not because any case here is about them.
  #
  # PF_PROBLEM_INPUT_SOURCE_DIR is the fixture path, on the same definition
  # pf_ProblemInputTests already uses it for: the last case reads
  # tests/fixtures/lr/local_leaf from disk so the document an author actually
  # writes is what the mark is asserted on.
  #-------------------------------------------------------------------------
  add_executable(pf_LocalPlacement_Tests
    tests/unit/pf_LocalPlacement_Tests.cpp
    pf_ProblemGraph_Builder.cpp
    pf_ResourceDrive.cpp
    pf_ZimplStaging.cpp
    pf_Graph.cpp
    pf_GraphMap.cpp
    pf_Command.cpp
    pf_Commands.cpp
    pf_DataCollection_Module.cpp
    pf_PhysicalNode_Module.cpp
    pf_Rmp_Module.cpp
    pf_Subprob_Module.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_LocalPlacement_Tests Messenger.idl)
  pf_common_target_setup(pf_LocalPlacement_Tests)
  target_include_directories(pf_LocalPlacement_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_LocalPlacement_Tests PRIVATE pf_problem_input)
  target_compile_definitions(
    pf_LocalPlacement_Tests
    PRIVATE PF_PROBLEM_INPUT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME pf_LocalPlacement COMMAND pf_LocalPlacement_Tests)
  set_tests_properties(pf_LocalPlacement PROPERTIES LABELS "unit;fast;public")

  #-------------------------------------------------------------------------
  # The pf_ResponseTable unit target.
  #
  # No solver, no DDS beyond the envelope types: the table maps a correlation
  # tuple to a slot, which is exactly what makes the exact-round rejection
  # checkable without a constellation. Mirrors pf_ReplyTable_Tests' shape.
  #-------------------------------------------------------------------------
  add_executable(pf_ResponseTable_Tests
    tests/unit/pf_ResponseTable_Tests.cpp
    pf_ResponseTable.cpp
    pf_ResourceEnvelope_Types.cpp
  )
  target_compile_features(pf_ResponseTable_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ResponseTable_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  # pf_ResourceEnvelope_Types serializes through pf_Json, which lives in the
  # transport-neutral schema library.
  target_link_libraries(pf_ResponseTable_Tests PRIVATE pf_problem_input)
  add_test(NAME pf_ResponseTable COMMAND pf_ResponseTable_Tests)
  set_tests_properties(pf_ResponseTable PROPERTIES LABELS "unit;fast;public")

  # Rules the reply and response tables and the column verifier hold where a
  # round's two threads meet (the collector arms and waits; the listener's
  # hooks route replies, failures and pauses), one named test a rule.
  add_executable(pf_TableRules_Tests
    tests/unit/pf_TableRules_Tests.cpp
    pf_ReplyTable.cpp
    pf_ResponseTable.cpp
    pf_ResourceEnvelope_Types.cpp
  )
  target_compile_features(pf_TableRules_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_TableRules_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_TableRules_Tests PRIVATE pf_problem_input)
  foreach(pf_table_rule
          "pf_PauseRetiresItsOwnIterationOnly=pause_iteration"
          "pf_RetirementCauseIsWrittenOnce=cause_once"
          "pf_ArmKeepsHeldServiceLookup=held_service"
          "pf_RearmForgetsReplacedService=replaced_service"
          "pf_VerifierRefusesNonFiniteSum=verifier_finite")
    string(REPLACE "=" ";" pf_table_rule_pair "${pf_table_rule}")
    list(GET pf_table_rule_pair 0 pf_table_rule_name)
    list(GET pf_table_rule_pair 1 pf_table_rule_case)
    add_test(NAME ${pf_table_rule_name} COMMAND pf_TableRules_Tests ${pf_table_rule_case})
    set_tests_properties(${pf_table_rule_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  #-------------------------------------------------------------------------
  # The resource allocation stale-drop watermark.
  #
  # The leaf half of the rule. The producer's round number is monotonic across
  # a mid's campaigns (pf_BendersMaster::setRoundBase()), and this target pins
  # that the watermark it is measured against STILL REJECTS a genuinely stale
  # allocation -- the property a rule that merely restored acceptance would
  # throw away.
  #
  # Same toolchain as pf_RefusalInventory_Tests, and for the same reason: the
  # listener's header carries the generated Messenger types, so the target
  # needs OPENDDS_TARGET_SOURCES and the common setup even though the rule
  # under test touches no reader at all. That the class links into a target
  # with no solver manager is by design -- see pf_ResourceAllocation_Listener.h,
  # which takes a std::function sink for exactly this reason.
  #-------------------------------------------------------------------------
  add_executable(pf_AllocationWatermark_Tests
    tests/unit/pf_AllocationWatermark_Tests.cpp
    pf_ResourceAllocation_Listener.cpp
    pf_Command.cpp
    pf_Commands.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_AllocationWatermark_Tests Messenger.idl)
  pf_common_target_setup(pf_AllocationWatermark_Tests)
  target_include_directories(pf_AllocationWatermark_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_AllocationWatermark_Tests PRIVATE pf_problem_input)
  add_test(NAME pf_AllocationWatermark COMMAND pf_AllocationWatermark_Tests)
  set_tests_properties(pf_AllocationWatermark PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_RestartedParentIsNotStale COMMAND pf_AllocationWatermark_Tests restart)
  set_tests_properties(pf_RestartedParentIsNotStale PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_RetiredWriterStaysRetired COMMAND pf_AllocationWatermark_Tests retired_writer)
  set_tests_properties(pf_RetiredWriterStaysRetired PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_OnlyARestartRetiresAWriter COMMAND pf_AllocationWatermark_Tests only_restart)
  set_tests_properties(pf_OnlyARestartRetiresAWriter PROPERTIES LABELS "unit;fast;public")
  # A selective update of a resource leaf waits for its parent's end of the campaign the leaf serves.
  add_executable(pf_ResourceRevisionGuard_Tests tests/unit/pf_ResourceRevisionGuard_Tests.cpp)
  target_compile_features(pf_ResourceRevisionGuard_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ResourceRevisionGuard_Tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME pf_ResourceUpdateIsRefusedMidCampaign COMMAND pf_ResourceRevisionGuard_Tests)
  set_tests_properties(pf_ResourceUpdateIsRefusedMidCampaign PROPERTIES LABELS "unit;fast;public")

  #-------------------------------------------------------------------------
  # The request/reply DataWriter QoS composition.
  #
  # TRANSIENT_LOCAL + KEEP_ALL turns max_samples_per_instance into a lifetime
  # write budget per (master, child) instance; the 65th write fails with
  # RETCODE_TIMEOUT and the deep DW-over-Benders configs hang (measured). The
  # writer sites use KEEP_LAST(16), and this target pins that composition.
  #
  # The QoS is composed inline in three translation units, with no shared
  # builder to call, so the test reads the three sites through
  # PF_S012_SOURCE_DIR -- the pf_ServicesRepo_Schema_Tests idiom. That also
  # means the target links nothing: no OPENDDS_TARGET_SOURCES, no Messenger
  # types, no service objects. It is a pure text-and-rule check and runs in
  # milliseconds.
  #-------------------------------------------------------------------------
  add_executable(pf_RequestReplyWriterQos_Tests
    tests/unit/pf_RequestReplyWriterQos_Tests.cpp
  )
  target_compile_definitions(
    pf_RequestReplyWriterQos_Tests
    PRIVATE PF_S012_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME pf_RequestReplyWriterQos COMMAND pf_RequestReplyWriterQos_Tests)
  set_tests_properties(pf_RequestReplyWriterQos PROPERTIES LABELS "unit;fast;public")
endif()

#
# The in-process Zimpl compiler: pf_ZimplBridge (zimpl(1)'s main() replicated
# against the linked front end) and pf_ZimplCompiler (the facade with its
# InProcess and CliProcess backends).  The two solver managers reach it
# through pf_ZimplSeam (below).
#
# Composition is decision D1 of docs/design/zimpl_inprocess_survey.md.
# libzimpl.a is the FRONT END ONLY -- xlpglue, zlpglue, ratlpstore and the
# writers are compiled into the zimpl executable, not into the archive -- so
# five vendor sources have to be compiled here.  zimpl.c is never compiled (it
# defines main) and zimpllib.c is never compiled or linked (D2: the bridge owns
# zpl_exit, so an error longjmps instead of calling exit()).
#
# The vendor objects MUST be compiled with NDEBUG, whatever this build's type
# is.  It is not a performance choice: zimpl/mme.h adds an "unsigned int sid"
# member to shared structs (zimpl/mono.h struct mono, among others) when NDEBUG
# is absent, and the installed archive is a Release build.  Mixing the two
# layouts in one process is silent memory corruption.
set(ZIMPL_LIB_ROOT "$ENV{ZIMPL_LIB_INSTALL_DIR}" CACHE PATH
    "Root of the Zimpl library install (libzimpl-pic.a plus headers)")
set(ZIMPL_LIB_SRC_ROOT "$ENV{ZIMPL_LIB_SRC_DIR}" CACHE PATH
    "Root of the pinned Zimpl source tree")

if(NOT ZIMPL_LIB_SRC_ROOT)
  set(ZIMPL_LIB_SRC_ROOT "$ENV{HOME}/dev/vendor/src/zimpl-lib")
endif()

set(pf_zimpl_archive    "${ZIMPL_LIB_ROOT}/lib/libzimpl-pic.a")
set(pf_zimpl_includes   "${ZIMPL_LIB_ROOT}/include")
set(pf_zimpl_vendor_dir "${ZIMPL_LIB_SRC_ROOT}/src/zimpl")

if(EXISTS "${pf_zimpl_archive}" AND EXISTS "${pf_zimpl_vendor_dir}/xlpglue.c")

  # D1: the sources the archive does not contain.  Unmodified, upstream headers
  # intact, compiled straight out of the pinned vendor tree.
  #
  # D1 names five and says the other writers are needed "only if formats beyond
  # MPS are ever wanted".  That is true of the RUNTIME and false of the LINK:
  # lps_write() and zlp_orderfile()/zlp_mstfile() dispatch through a plain
  # switch (ratlpstore.c:1870-1890, zlpglue.c:146,159), so lpf_write, qbo_write,
  # opb_write, lps_orderfile and lps_mstfile are undefined references whether or
  # not those formats are ever asked for.  The alternative -- stubbing them --
  # would put PlasticFog code behind a vendor symbol name and turn a wrong
  # format into a silent no-op, so all ten are compiled instead.  Recorded as an
  # erratum against D1 in docs/design/pf_zimpl_compiler.md.
  add_library(pf_zimpl_vendor OBJECT
    "${pf_zimpl_vendor_dir}/xlpglue.c"
    "${pf_zimpl_vendor_dir}/zlpglue.c"
    "${pf_zimpl_vendor_dir}/ratlpstore.c"
    "${pf_zimpl_vendor_dir}/ratmpswrite.c"
    "${pf_zimpl_vendor_dir}/ratpresolve.c"
    "${pf_zimpl_vendor_dir}/ratlpfwrite.c"
    "${pf_zimpl_vendor_dir}/ratmstwrite.c"
    "${pf_zimpl_vendor_dir}/ratopbwrite.c"
    "${pf_zimpl_vendor_dir}/ratordwrite.c"
    "${pf_zimpl_vendor_dir}/ratqbowrite.c"
  )
  target_include_directories(pf_zimpl_vendor PRIVATE "${pf_zimpl_includes}")
  target_compile_definitions(pf_zimpl_vendor PRIVATE NDEBUG)
  set_target_properties(pf_zimpl_vendor PROPERTIES POSITION_INDEPENDENT_CODE ON)

  # pf_ZimplSeam is what the two solver managers call.  It lives with the
  # compiler rather than with the services because both services need it and
  # neither owns it, and it pulls in no DDS.
  add_library(pf_zimpl_compiler STATIC
    pf_zimpl/pf_ZimplBridgeGlue.c
    pf_zimpl/pf_ZimplBridge.cpp
    pf_zimpl/pf_ZimplCompiler.cpp
    pf_zimpl/pf_ZimplSource_Registry.cpp
    pf_zimpl/pf_ZimplArtifact_Cache.cpp
    pf_zimpl/pf_ZimplModelText.cpp
    pf_zimpl/pf_ZimplPatch.cpp
    pf_ZimplSeam.cpp
    $<TARGET_OBJECTS:pf_zimpl_vendor>
  )
  target_compile_features(pf_zimpl_compiler PUBLIC cxx_std_17)
  target_include_directories(pf_zimpl_compiler
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/pf_zimpl
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} "${pf_zimpl_includes}"
  )
  # Only the translation units that see the Zimpl headers need NDEBUG; the
  # facade does not include them and follows the build type like everything
  # else.
  set_source_files_properties(
    pf_zimpl/pf_ZimplBridgeGlue.c
    pf_zimpl/pf_ZimplBridge.cpp
    PROPERTIES COMPILE_DEFINITIONS NDEBUG
  )
  set_target_properties(pf_zimpl_compiler PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_link_libraries(pf_zimpl_compiler
    PUBLIC  pf_problem_input            # pf_Hash::sha256 for the request digest
    PRIVATE "${pf_zimpl_archive}" gmp z m
  )

  # Z3: the seam.  The two solver managers compile through the facade instead
  # of popen(), so the product executables link it.  PRIVATE because
  # nothing downstream of them needs the compiler's headers.
  target_include_directories(pf_RmpService PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/pf_zimpl)
  target_link_libraries(pf_RmpService PRIVATE pf_zimpl_compiler)
  target_include_directories(pf_SubService PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/pf_zimpl)
  target_link_libraries(pf_SubService PRIVATE pf_zimpl_compiler)

  # The parity backend: reads a case directory, runs one backend, writes the
  # artifacts where tests/tools/zimpl_parity.sh expects them.  Gated like every
  # other test tool in this file, so a default configure still builds nothing
  # but the product.
  if(PF_BUILD_UNIT_TESTS OR PF_BUILD_TEST_TOOLS)
    add_executable(pf_ZimplParityTool pf_zimpl/pf_ZimplParityTool.cpp)
    target_compile_features(pf_ZimplParityTool PRIVATE cxx_std_17)
    target_link_libraries(pf_ZimplParityTool PRIVATE pf_zimpl_compiler)
    # A revision's patched model against the compile of the same revision, unit by unit of two staging plans.
    add_executable(pf_ZimplPatchCompare tests/tools/pf_ZimplPatchCompare.cpp)
    target_compile_features(pf_ZimplPatchCompare PRIVATE cxx_std_17)
    target_include_directories(pf_ZimplPatchCompare PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(pf_ZimplPatchCompare PRIVATE pf_zimpl_compiler)
  endif()

  if(PF_BUILD_UNIT_TESTS)
    add_executable(pf_ZimplCompiler_Tests tests/unit/pf_ZimplCompiler_Tests.cpp)
    target_compile_features(pf_ZimplCompiler_Tests PRIVATE cxx_std_17)
    target_include_directories(pf_ZimplCompiler_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(pf_ZimplCompiler_Tests PRIVATE pf_zimpl_compiler)
    target_compile_definitions(pf_ZimplCompiler_Tests
      PRIVATE PF_ZIMPL_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/zimpl_parity")

    add_test(NAME pf_ZimplCompiler COMMAND pf_ZimplCompiler_Tests)
    set_tests_properties(pf_ZimplCompiler PROPERTIES LABELS "unit;fast;public")
    # Where model files live in shared memory: each process's its own, a gone process's removed, the compiler's
    # staging under the account's own root.
    add_executable(pf_ZimplMaterialize_Tests tests/unit/pf_ZimplMaterialize_Tests.cpp)
    target_compile_features(pf_ZimplMaterialize_Tests PRIVATE cxx_std_17)
    target_include_directories(pf_ZimplMaterialize_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(pf_ZimplMaterialize_Tests PRIVATE pf_zimpl_compiler)
    foreach(pf_shm_rule
        "pf_ModelFilesArePerProcess=per_process"
        "pf_GoneProcessModelFilesAreSwept=swept"
        "pf_CompilerStagingIsPerAccount=per_account")
      string(REPLACE "=" ";" pf_shm_pair "${pf_shm_rule}")
      list(GET pf_shm_pair 0 pf_shm_name)
      list(GET pf_shm_pair 1 pf_shm_case)
      add_test(NAME ${pf_shm_name} COMMAND pf_ZimplMaterialize_Tests ${pf_shm_case})
      set_tests_properties(${pf_shm_name} PROPERTIES LABELS "unit;fast;public")
    endforeach()
    # A data change without a recompile: the roles the model's text gives its parameters, each value class patched
    # to the compile's bytes, structural changes recompiled, the changes the patch declines, the seam's record.
    add_executable(pf_ZimplPatch_Tests tests/unit/pf_ZimplPatch_Tests.cpp)
    target_compile_features(pf_ZimplPatch_Tests PRIVATE cxx_std_17)
    target_include_directories(pf_ZimplPatch_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(pf_ZimplPatch_Tests PRIVATE pf_zimpl_compiler)
    foreach(pf_patch_rule
        "pf_ModelTextGivesEachPositionItsRole=roles"
        "pf_EachValueClassPatchesToTheCompiledBytes=classes"
        "pf_StructuralChangesRecompile=structure"
        "pf_ThePatchDeclinesWhatTheWriterPlacesElsewhere=declines"
        "pf_TheRevisionRecordSaysHowTheModelWasMade=record")
      string(REPLACE "=" ";" pf_patch_pair "${pf_patch_rule}")
      list(GET pf_patch_pair 0 pf_patch_name)
      list(GET pf_patch_pair 1 pf_patch_case)
      add_test(NAME ${pf_patch_name} COMMAND pf_ZimplPatch_Tests ${pf_patch_case})
      set_tests_properties(${pf_patch_name} PROPERTIES LABELS "unit;fast;public")
    endforeach()
    # The model-text reading's reserved words are the words of Zimpl's scanner, read from the vendor's own file, and
    # each second spelling the scanner gives one is read as the first.
    add_test(NAME pf_ModelTextReadsEveryWordAndSpellingOfZimplsScanner
      COMMAND pf_ZimplPatch_Tests words "${pf_zimpl_vendor_dir}/mmlscan.l")
    set_tests_properties(pf_ModelTextReadsEveryWordAndSpellingOfZimplsScanner PROPERTIES LABELS "unit;fast;public")
    # Every fixture's update document, and the f5 family's revisions at 64 and 256 devices: the patched model is the
    # compiled model, node by node.
    add_test(NAME pf_FixtureUpdatesPatchToTheCompiledBytes
      COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_PatchedRevision_Tests.py" fixtures
              "$<TARGET_FILE:pf_App>" "$<TARGET_FILE:pf_ZimplPatchCompare>")
    set_tests_properties(pf_FixtureUpdatesPatchToTheCompiledBytes PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
    add_test(NAME pf_FamilyRevisionsPatchToTheCompiledBytes
      COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_PatchedRevision_Tests.py" families
              "$<TARGET_FILE:pf_App>" "$<TARGET_FILE:pf_ZimplPatchCompare>")
    set_tests_properties(pf_FamilyRevisionsPatchToTheCompiledBytes PROPERTIES LABELS "unit;fast;public" TIMEOUT 600)
    # The small models of tests/fixtures/revision_edges, one revision each, every case within a second: a model whose
    # MPS has no RHS line, a side of which the revision moves; and a word of Zimpl in its second spelling or a string
    # between single quotes, read as Zimpl reads them.
    add_test(NAME pf_ARevisionOfAModelWithNoRhsLineEndsAtTheCompiledBytes
      COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_PatchedRevision_Tests.py" no_rhs
              "$<TARGET_FILE:pf_App>" "$<TARGET_FILE:pf_ZimplPatchCompare>")
    set_tests_properties(pf_ARevisionOfAModelWithNoRhsLineEndsAtTheCompiledBytes PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)
    add_test(NAME pf_EverySpellingOfTheModelTextIsReadAsZimplReadsIt
      COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_PatchedRevision_Tests.py" spellings
              "$<TARGET_FILE:pf_App>" "$<TARGET_FILE:pf_ZimplPatchCompare>")
    set_tests_properties(pf_EverySpellingOfTheModelTextIsReadAsZimplReadsIt PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)
    # A malformed define is refused by name by both backends; a valid one compiles alike in both.
    # Every model of the Zimpl language reference compiles with the product's compiler.
    add_test(NAME pf_ZimplReferenceExamplesCompile
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_ZimplReferenceExamples_Tests.sh"
              "$<TARGET_FILE:pf_ZimplParityTool>")
    set_tests_properties(pf_ZimplReferenceExamplesCompile PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)
    add_test(NAME pf_ZimplDefineContract
      COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_ZimplDefineContract_Tests.py"
              "$<TARGET_FILE:pf_ZimplParityTool>")
    set_tests_properties(pf_ZimplDefineContract PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)

    # The source registry and the artifact cache (rulings ZD3 and ZD4).  It
    # links the same archive as the compiler test because the single-flight
    # assertion counts REAL bridge invocations rather than a stub's calls, and
    # the persistence assertions need something worth persisting.
    add_executable(pf_ZimplRegistry_Tests tests/unit/pf_ZimplRegistry_Tests.cpp)
    target_compile_features(pf_ZimplRegistry_Tests PRIVATE cxx_std_17)
    target_include_directories(pf_ZimplRegistry_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(pf_ZimplRegistry_Tests PRIVATE pf_zimpl_compiler)
    target_compile_definitions(pf_ZimplRegistry_Tests
      PRIVATE PF_ZIMPL_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/zimpl_parity")

    add_test(NAME pf_ZimplRegistry COMMAND pf_ZimplRegistry_Tests)
    set_tests_properties(pf_ZimplRegistry PROPERTIES LABELS "unit;fast;public")
  endif()

else()

  # Fatal rather than advisory: the
  # compiler is required, because pf_RmpService and
  # pf_SubService compile their models through it, so a configure that skips
  # it produces two executables that cannot link.  Failing here names the
  # cause instead of leaving an undefined-reference wall to decode.
  message(FATAL_ERROR
    "Zimpl library not found (archive '${pf_zimpl_archive}', sources "
    "'${pf_zimpl_vendor_dir}'). pf_RmpService and pf_SubService compile their "
    "models through it. Set ZIMPL_LIB_INSTALL_DIR and ZIMPL_LIB_SRC_DIR.")

endif()

#---------------------------------------------------------------------------
# THE ENGINE SEAM.
#
# pf_SolverEngine is a named interface over the COIN-OR solvers this runtime
# actually calls, extracted from the inventoried call sites and wrapping them
# with no behaviour change.  docs/design/engine_seam.md is the design;
# pf_SolverEngine.h carries the inventory and the dip-exclusion rationale.
#
# The four units go into BOTH solver services because both resolve engines
# through the same registry: the RMP service for the Benders master (clp for a
# pure-LP master, cbc for an integral one) and the subproblem service for the
# price child (symphony) and the resource child (clp).  One registry compiled
# into both is what makes "the same name resolves to the same engine" a fact
# rather than a coincidence -- the argument the resource-directed block above
# records for pf_ResourceDrive.
#---------------------------------------------------------------------------
#---------------------------------------------------------------------------
# HiGHS.  THE VENDOR REQUIREMENT.
#
# HIGHS_INSTALL_DIR is HARD-REQUIRED, exactly as
# ZIMPL_LIB_INSTALL_DIR is: an absent vendor directory is a configure-time
# FATAL_ERROR carrying the export line, not a quiet feature drop.  The Zimpl Z3
# precedent is the argument -- a build that silently omits an engine produces a
# binary whose capability set depends on the machine that built it, and the
# refusal a document gets back would then depend on the builder's shell rather
# than on the contract.
#
# tests/tools/highs_vendor.sh is what populates the directory (pin v1.15.1,
# commit 04024d701f79feb8e2f18bc3df0dffc04ef05088, MIT).  It installs a STATIC
# PIC archive, which is why only libhighs.a is named below and why nothing has
# to be staged beside the services at run time.
#---------------------------------------------------------------------------
if(NOT DEFINED ENV{HIGHS_INSTALL_DIR})
  message(FATAL_ERROR
    "HIGHS_INSTALL_DIR is not set, and the engine seam now requires HiGHS.\n"
    "Vendor it with tests/tools/highs_vendor.sh, then export:\n"
    "  export HIGHS_INSTALL_DIR=$HOME/dev/vendor/install/highs\n"
    "(append that line to ~/dev/tools/env_foundational_framework.sh to make it "
    "permanent).")
endif()

set(HIGHS_INSTALL_DIR "$ENV{HIGHS_INSTALL_DIR}")
set(HIGHS_INCLUDE_DIR "${HIGHS_INSTALL_DIR}/include/highs")

# The archive lands in lib/ or lib64/ depending on the host's GNUInstallDirs.
# Resolved here, once, rather than guessed at each use site.
find_library(HIGHS_LIBRARY
  NAMES highs
  PATHS "${HIGHS_INSTALL_DIR}/lib" "${HIGHS_INSTALL_DIR}/lib64"
  NO_DEFAULT_PATH
)
if(NOT HIGHS_LIBRARY)
  message(FATAL_ERROR
    "HIGHS_INSTALL_DIR is set to '${HIGHS_INSTALL_DIR}' but no libhighs was "
    "found under its lib/ or lib64/.  Re-run tests/tools/highs_vendor.sh "
    "--rebuild.")
endif()

# A HIGHS_LIBRARY already in the cache -- or put there
# by a preset -- short-circuits the find_library above, so a path that does not
# exist passes that check and fails only at link time, as a missing
# /lib/libhighs.a. The ubuntu-tsan preset names
# $env{HIGHS_TSAN_INSTALL_DIR}/lib/libhighs.a, the TSan-instrumented HiGHS;
# with that variable unset the path is /lib/libhighs.a. Refuse it here, with a
# sentence.
if(NOT EXISTS "${HIGHS_LIBRARY}")
  message(FATAL_ERROR
    "HIGHS_LIBRARY is '${HIGHS_LIBRARY}', which does not exist.\n"
    "The ordinary trees (build, build-tests, build-asan) find libhighs under "
    "HIGHS_INSTALL_DIR ('${HIGHS_INSTALL_DIR}'). The ubuntu-tsan preset names "
    "$HIGHS_TSAN_INSTALL_DIR/lib/libhighs.a, the TSan-instrumented HiGHS that "
    "tests/tools/highs_vendor.sh --tsan builds; set it on the configure line or "
    "export it:\n"
    "  export HIGHS_TSAN_INSTALL_DIR=$HOME/dev/vendor/install/highs-tsan")
endif()

# pf_Engine_CuOpt.cpp is in the seam's shared source list.
#
# NOTE WHAT DOES *NOT* APPEAR ANYWHERE IN THIS FILE: no
# find_package(cuopt), no CUOPT_INSTALL_DIR, no include directory, no library.
# There is NO BUILD-TIME DEPENDENCY ON cuOpt of any kind, by construction --
# the adapter reaches its entire API surface through dlopen/dlsym at run time
# (pf_cuopt_c_decls.h is our own hand-derived declaration subset). A machine
# with no cuOpt and no GPU configures, compiles, links and passes the default
# matrix unchanged, and that property is what the whole adapter is arranged
# around. ${CMAKE_DL_LIBS} below is the only thing the engine layer gains.
set(pf_engine_seam_sources
  pf_SolverEngine.cpp
  pf_Engine_Clp.cpp
  pf_Engine_Cbc.cpp
  pf_Engine_Symphony.cpp
  pf_Engine_Highs.cpp
  pf_Engine_CuOpt.cpp
)

target_sources(pf_RmpService PRIVATE ${pf_engine_seam_sources})
target_sources(pf_SubService PRIVATE ${pf_engine_seam_sources})

# Every target that compiles pf_SolverEngine.cpp needs HiGHS, because the
# registry CONSTRUCTS pf_Engine_Highs -- create("highs") is reachable code,
# not a declaration.
foreach(pf_highs_target pf_RmpService pf_SubService)
  target_include_directories(${pf_highs_target} PRIVATE ${HIGHS_INCLUDE_DIR})
  target_link_libraries(${pf_highs_target} PRIVATE ${HIGHS_LIBRARY})
endforeach()

# libCbc is named for pf_SubService ONLY here.  The subproblem service never
# called Cbc and still does not: it resolves "clp" and "symphony".  But the
# registry it links can construct any of the three, so pf_Engine_Cbc.cpp is
# compiled into it and CbcModel has to resolve at link time.  The RMP service
# already carries Cbc through coinor_rmp_libs.  Named here rather than added to
# coinor_sub_libs, which the price path depends on staying exactly as it is.
target_link_libraries(pf_SubService PRIVATE
  ${COIN_OR_LIB_DIR}/libCbc.so
)

if(PF_BUILD_UNIT_TESTS)
  # pf_BendersMaster_Tests compiles pf_BendersMaster.cpp directly, and that
  # unit resolves its engines through the registry, so the test target needs
  # the seam too: ${pf_engine_seam_sources} is set in this block.
  target_sources(pf_BendersMaster_Tests PRIVATE ${pf_engine_seam_sources})
  target_include_directories(pf_BendersMaster_Tests PRIVATE ${HIGHS_INCLUDE_DIR})
  target_link_libraries(pf_BendersMaster_Tests PRIVATE ${HIGHS_LIBRARY})

  #-------------------------------------------------------------------------
  # The seam's own target.  It links the SAME wrappers the services link and
  # the same COIN libraries, because the point of the LP parity check is to
  # solve one model twice -- once through a naked OsiClpSolverInterface and
  # once through the registry -- and a test built against a different
  # toolchain than the product would not be comparing the product's paths.
  #-------------------------------------------------------------------------
  add_executable(pf_SolverEngine_Tests
    tests/unit/pf_SolverEngine_Tests.cpp
    pf_SolverEngine.cpp
    pf_Engine_Clp.cpp
    pf_Engine_Cbc.cpp
    pf_Engine_Symphony.cpp
    pf_Engine_Highs.cpp
    pf_Engine_CuOpt.cpp
  )
  target_compile_features(pf_SolverEngine_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_SolverEngine_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
      ${HIGHS_INCLUDE_DIR}
  )
  target_link_libraries(pf_SolverEngine_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
      ${COIN_OR_LIB_DIR}/libCgl.so
      ${COIN_OR_LIB_DIR}/libOsi.so
      ${HIGHS_LIBRARY}
      # Named explicitly because this target deliberately does NOT link
      # pf_problem_input (pf_SolverEngine_Tests records why), so it does not
      # inherit the dl setting the codec library carries.
      ${CMAKE_DL_LIBS}
  )

  # Rules of the adapters' words and limits, each a named test on the adapter's
  # own verb, with the engine test's sources and link line. The limit cases give
  # a one-second limit to solves that take far longer; a case that does not end
  # within a minute has not been limited.
  add_executable(pf_EngineRules_Tests
    tests/unit/pf_EngineRules_Tests.cpp
    pf_SolverEngine.cpp
    pf_Engine_Clp.cpp
    pf_Engine_Cbc.cpp
    pf_Engine_Symphony.cpp
    pf_Engine_Highs.cpp
    pf_Engine_CuOpt.cpp
  )
  target_compile_features(pf_EngineRules_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_EngineRules_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
      ${HIGHS_INCLUDE_DIR}
  )
  target_link_libraries(pf_EngineRules_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
      ${COIN_OR_LIB_DIR}/libCgl.so
      ${COIN_OR_LIB_DIR}/libOsi.so
      ${HIGHS_LIBRARY}
      ${CMAKE_DL_LIBS}
  )
  foreach(pf_engine_rule
          "pf_CbcGapStopIsExactOnlyWithinTolerance=cbc_gap"
          "pf_SymphonyLpHonoursItsLimit=symphony_lp_limit"
          "pf_CbcClpHeldTreeHonoursItsLimit=cbc_clp_limit"
          "pf_CbcProbeKeepsToTheRequestsLimit=cbc_probe_limit"
          "pf_HighsProbeKeepsToTheRequestsLimit=highs_probe_limit"
          "pf_CbcPricesAContinuousBlock=cbc_lp_block"
          "pf_SymphonyResolveReportsItsOwnObjective=symphony_resolve"
          "pf_SymphonyTakesABinaryInNoRow=symphony_unrowed"
          "pf_SymphonyFailedLoadIsAFailure=symphony_load"
          "pf_SymphonySaysNothingFalseOfAFirstSolve=symphony_quiet")
    string(REPLACE "=" ";" pf_engine_rule_pair "${pf_engine_rule}")
    list(GET pf_engine_rule_pair 0 pf_engine_rule_name)
    list(GET pf_engine_rule_pair 1 pf_engine_rule_case)
    add_test(NAME ${pf_engine_rule_name} COMMAND pf_EngineRules_Tests ${pf_engine_rule_case})
    set_tests_properties(${pf_engine_rule_name} PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)
  endforeach()

  #-------------------------------------------------------------------------
  # THE HiGHS MATH GATE.
  #
  # The orientation of a new solver's duals and rays is measured against hand
  # arithmetic, independent of any adapter that depends on it.  It links BOTH
  # HiGHS and OsiClp because the gate's central claim is
  # a comparison -- the cut HiGHS's ray builds must equal the one
  # pf_BendersCuts derives from Clp's -- and a target that could only see one
  # of the two could not make it.
  #
  # pf_BendersCuts.cpp is compiled in (with its DDS-free companions, exactly
  # as pf_BendersCuts_Tests does it) rather than linked from a library,
  # because the cut algebra is the thing being agreed with.
  #-------------------------------------------------------------------------
  add_executable(pf_EngineHighs_MathGate_Tests
    tests/unit/pf_EngineHighs_MathGate_Tests.cpp
    pf_BendersCuts.cpp
    pf_ResourceEnvelope_Types.cpp
    pf_Json.cpp
    pf_Hash.cpp
  )
  target_compile_features(pf_EngineHighs_MathGate_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_EngineHighs_MathGate_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
      ${HIGHS_INCLUDE_DIR}
  )
  target_link_libraries(pf_EngineHighs_MathGate_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
      ${HIGHS_LIBRARY}
      Threads::Threads
  )

  add_test(NAME pf_EngineHighs_MathGate COMMAND pf_EngineHighs_MathGate_Tests)
  set_tests_properties(pf_EngineHighs_MathGate PROPERTIES LABELS "unit;fast;public")

  #-------------------------------------------------------------------------
  # CROSS-ENGINE PARITY.
  #
  # Links the registry and all four wrappers, because the thing under test is
  # pf_Engine_Highs as the REGISTRY constructs it rather than a HiGHS call
  # written for the occasion.  It also links pf_problem_input, DDS-free, so it
  # can assert the submit-time answer on `engine: highs` without pulling
  # OpenDDS into a solver unit test.
  #-------------------------------------------------------------------------
  add_executable(pf_EngineHighs_Parity_Tests
    tests/unit/pf_EngineHighs_Parity_Tests.cpp
    pf_SolverEngine.cpp
    pf_Engine_Clp.cpp
    pf_Engine_Cbc.cpp
    pf_Engine_Symphony.cpp
    pf_Engine_Highs.cpp
    pf_Engine_CuOpt.cpp
    pf_BendersCuts.cpp
    pf_ResourceEnvelope_Types.cpp
  )
  target_compile_features(pf_EngineHighs_Parity_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_EngineHighs_Parity_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
      ${HIGHS_INCLUDE_DIR}
  )
  target_link_libraries(pf_EngineHighs_Parity_Tests
    PRIVATE
      pf_problem_input
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
      ${COIN_OR_LIB_DIR}/libCgl.so
      ${COIN_OR_LIB_DIR}/libOsi.so
      ${HIGHS_LIBRARY}
  )

  add_test(NAME pf_EngineHighs_Parity COMMAND pf_EngineHighs_Parity_Tests)
  set_tests_properties(pf_EngineHighs_Parity PROPERTIES LABELS "unit;fast;public")

  add_test(NAME pf_SolverEngine COMMAND pf_SolverEngine_Tests)
  set_tests_properties(pf_SolverEngine PROPERTIES LABELS "unit;fast;public")

  #-------------------------------------------------------------------------
  # THE IN-PROCESS PRICING CORE, proven without a constellation.
  #
  # Same shape and same reason as pf_MidPricing_Tests: a column that is merely
  # suboptimal is a well-formed column, the master will price it, and the
  # campaign converges confidently to the wrong number.  The only place that
  # can be caught is against a feasible set small enough to enumerate by hand,
  # in a target that links COIN-OR and the engine seam and NOTHING of DDS.
  #
  # It is defined HERE rather than beside pf_MidPricing_Tests because it
  # resolves its engines through the registry, and ${pf_engine_seam_sources}
  # is set further down this file than that block.
  #
  # The fixture directory is passed as an argument rather than assumed from a
  # working directory, so the test is invariant to where CTest launches it.
  add_executable(pf_LocalPricing_Tests
    tests/unit/pf_LocalPricing_Tests.cpp
    pf_LocalPricing.cpp
    pf_MidPricing.cpp
    # The failure hand-off builds a pf_NoSolutionOutcome and the test
    # runs it through pf_ResolveNoSolution() -- the SAME decision function the
    # RMP's policy action calls -- so that "a local failure resolves exactly as
    # a remote one" is asserted against the real matrix rather than a copy of
    # it. pf_FailurePolicy.cpp depends on nothing but pf_Error.
    pf_FailurePolicy.cpp
    ${pf_engine_seam_sources}
  )
  target_compile_features(pf_LocalPricing_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_LocalPricing_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
      ${HIGHS_INCLUDE_DIR}
  )
  # OsiClp is NOT in coinor_rmp_libs (pf_BendersCuts_Tests records why), and
  # the local block's container is ALWAYS OsiClp, so it is named here.
  target_link_libraries(pf_LocalPricing_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
      ${COIN_OR_LIB_DIR}/libCgl.so
      ${COIN_OR_LIB_DIR}/libOsi.so
      ${HIGHS_LIBRARY}
      ${CMAKE_DL_LIBS}
  )

  add_test(NAME pf_LocalPricing
           COMMAND pf_LocalPricing_Tests
                   ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/lr/local_leaf)
  set_tests_properties(pf_LocalPricing PROPERTIES LABELS "unit;fast;public")
endif()

#---------------------------------------------------------------------------
# THE SYMPHONY GRANULARITY DRIVER.
#
# One program against the SYMPHONY the leaf links, driving the leaf's own seam
# (pf_SolverEngineRegistry::create("symphony"), loadFromArgv, solveMip) in the
# leaf's own order: two rounds on one environment against a reset() control.
# tests/tools/sym_granularity/README.md. Linked as pf_SolverEngine_Tests links
# the engines, because the registry it calls names all of them.
#---------------------------------------------------------------------------
if(PF_BUILD_TEST_TOOLS)
  add_executable(pf_SymGranularity
    tests/tools/sym_granularity/pf_SymGranularity.cpp
    pf_SolverEngine.cpp
    pf_Engine_Clp.cpp
    pf_Engine_Cbc.cpp
    pf_Engine_Symphony.cpp
    pf_Engine_Highs.cpp
    pf_Engine_CuOpt.cpp
  )
  target_compile_features(pf_SymGranularity PRIVATE cxx_std_17)
  target_include_directories(pf_SymGranularity
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
      ${HIGHS_INCLUDE_DIR}
  )
  target_link_libraries(pf_SymGranularity
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
      ${COIN_OR_LIB_DIR}/libCgl.so
      ${COIN_OR_LIB_DIR}/libOsi.so
      ${HIGHS_LIBRARY}
      ${CMAKE_DL_LIBS}
  )
endif()

#---------------------------------------------------------------------------
# THE cuOpt STUBS.
#
# Two plain C shared objects that implement the hand-derived declaration
# subset with canned behaviour. THEY DO NO MATHEMATICS -- see
# tests/tools/cuopt_stub/README.md, which says so first and at length. They
# exist so the dlopen order, the dlsym resolution, the status mapping and BOTH
# cuopt refusal branches are exercised on a machine with no GPU and no cuOpt,
# which is every machine in the default matrix.
#
# WRITTEN IN C AND LINKING NOTHING FROM THIS TREE, deliberately: the act under
# test is a dlopen of a FOREIGN library, and a stub that included our own
# headers would be testing something subtly different from what the product
# does.
#
# Under PF_BUILD_TEST_TOOLS, like every other fault-injection artefact, so a
# default configure produces byte-identical service binaries and nothing else.
#---------------------------------------------------------------------------
if(PF_BUILD_TEST_TOOLS)
  add_library(cuopt_stub SHARED tests/tools/cuopt_stub/cuopt_stub.c)
  set_target_properties(cuopt_stub PROPERTIES
    OUTPUT_NAME "cuopt_stub"
    C_STANDARD 99
    POSITION_INDEPENDENT_CODE ON
  )

  # The zero-cost variant: one model answered as optimal with objective 0, so a zero objective the library returns can
  # be told from one it did not return.
  add_library(cuopt_stub_zero SHARED tests/tools/cuopt_stub/cuopt_stub_zero.c)
  set_target_properties(cuopt_stub_zero PROPERTIES
    OUTPUT_NAME "cuopt_stub_zero"
    C_STANDARD 99
    POSITION_INDEPENDENT_CODE ON
  )

  # The symbol-poor variant. It stops in the MIDDLE of
  # pf_CuOptProbe::requiredSymbols() rather than at its end, so the probe must
  # report symbol_mismatch:cuOptSetParameter -- which proves the loop walks the
  # whole list instead of merely checking the last name.
  add_library(cuopt_stub_poor SHARED tests/tools/cuopt_stub/cuopt_stub_poor.c)
  set_target_properties(cuopt_stub_poor PROPERTIES
    OUTPUT_NAME "cuopt_stub_poor"
    C_STANDARD 99
    POSITION_INDEPENDENT_CODE ON
  )

  # The no_gpu fixture: every required symbol resolves, and cudaGetDeviceCount
  # honestly reports zero devices. It exists because the probe's FOURTH outcome
  # is the one branch that had never executed -- and on a fleet where most
  # machines have no GPU it is the outcome operators see most often.
  add_library(cuopt_stub_nogpu SHARED tests/tools/cuopt_stub/cuopt_stub_nogpu.c)
  set_target_properties(cuopt_stub_nogpu PROPERTIES
    OUTPUT_NAME "cuopt_stub_nogpu"
    C_STANDARD 99
    POSITION_INDEPENDENT_CODE ON
  )

  # THE FOURTH STUB. Every symbol resolves, a device is reported, and every
  # solve returns INFEASIBLE with NO certificate of any kind -- which is the one
  # condition that hands a recourse round to the guarantee's ray-capable
  # fallback. cuopt_stub.c cannot serve here: it classifies by SHAPE and
  # recognizes three matrices, none of which is a robot cell, so it would answer
  # UNKNOWN and the campaign would abort on a solver failure before reaching the
  # branch under test. A fourth library making a different claim, rather than a
  # widened classifier in the third -- the same trade as the no-GPU stub,
  # written instead of softening a claim.
  #
  # tests/e2e/run_engines.sh also builds this on demand with a bare `cc -shared`,
  # so --lane pfe-fallback does not require a -DPF_BUILD_TEST_TOOLS=ON tree. The
  # target exists so a configured build produces it beside the other three.
  add_library(cuopt_stub_infeasible SHARED tests/tools/cuopt_stub/cuopt_stub_infeasible.c)
  set_target_properties(cuopt_stub_infeasible PROPERTIES
    OUTPUT_NAME "cuopt_stub_infeasible"
    C_STANDARD 99
    POSITION_INDEPENDENT_CODE ON
  )

  # The LP-only variant: cuopt_stub.c without the integer interface (cuOptIsMIP). It passes the probe and solves the
  # stub's LP; the integer solve is refused on it by name.
  add_library(cuopt_stub_lp SHARED tests/tools/cuopt_stub/cuopt_stub.c)
  target_compile_definitions(cuopt_stub_lp PRIVATE PF_STUB_NO_INTEGER_INTERFACE)
  set_target_properties(cuopt_stub_lp PROPERTIES
    OUTPUT_NAME "cuopt_stub_lp"
    C_STANDARD 99
    POSITION_INDEPENDENT_CODE ON
  )

  # The variant whose solve throws: cuopt_stub.c compiled as C++ (cuopt_stub_throws.cpp), every entry point the same,
  # its solve letting a C++ exception out of the C interface where PF_STUB_THROW names it. C cannot throw, so this one
  # stub is C++; it links nothing from this tree either.
  add_library(cuopt_stub_throws SHARED tests/tools/cuopt_stub/cuopt_stub_throws.cpp)
  set_target_properties(cuopt_stub_throws PROPERTIES
    OUTPUT_NAME "cuopt_stub_throws"
    CXX_STANDARD 17
    POSITION_INDEPENDENT_CODE ON
  )
endif()

#---------------------------------------------------------------------------
# THE LOADER UNITS.
#
# The probe matrix, the status mapping table, and the truthfulness of the
# capability snapshot. It needs the STUBS at run time, so it is built only when
# BOTH options are on and it is handed their paths as a compile definition
# rather than guessing at a build layout.
#
# It links pf_problem_input as well as the engine layer, because the
# ordering rule -- role first, then probe -- is a claim about the two sides
# TOGETHER, and a target that could only see one of them could not assert it.
#---------------------------------------------------------------------------
if(PF_BUILD_UNIT_TESTS AND PF_BUILD_TEST_TOOLS)
  add_executable(pf_EngineCuOpt_Loader_Tests
    tests/unit/pf_EngineCuOpt_Loader_Tests.cpp
    pf_SolverEngine.cpp
    pf_Engine_Clp.cpp
    pf_Engine_Cbc.cpp
    pf_Engine_Symphony.cpp
    pf_Engine_Highs.cpp
    pf_Engine_CuOpt.cpp
  )
  target_compile_features(pf_EngineCuOpt_Loader_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_EngineCuOpt_Loader_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
      ${HIGHS_INCLUDE_DIR}
  )
  target_compile_definitions(pf_EngineCuOpt_Loader_Tests
    PRIVATE
      PF_CUOPT_STUB_PATH="$<TARGET_FILE:cuopt_stub>"
      PF_CUOPT_STUB_POOR_PATH="$<TARGET_FILE:cuopt_stub_poor>"
      PF_CUOPT_STUB_NOGPU_PATH="$<TARGET_FILE:cuopt_stub_nogpu>"
  )
  add_dependencies(pf_EngineCuOpt_Loader_Tests cuopt_stub cuopt_stub_poor cuopt_stub_nogpu)
  target_link_libraries(pf_EngineCuOpt_Loader_Tests
    PRIVATE
      pf_problem_input
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
      ${COIN_OR_LIB_DIR}/libCgl.so
      ${COIN_OR_LIB_DIR}/libOsi.so
      ${HIGHS_LIBRARY}
      ${CMAKE_DL_LIBS}
  )

  add_test(NAME pf_EngineCuOpt_Loader COMMAND pf_EngineCuOpt_Loader_Tests)
  set_tests_properties(pf_EngineCuOpt_Loader PROPERTIES LABELS "unit;fast;public")
  # Rules of the cuOpt adapter, each a named test through the stub library.
  foreach(pf_cuopt_rule
          "pf_CuOptFailedGetterObservesNothing=getter_failure"
          "pf_RawCuOptRefusesToSolveWithoutItsLimit=raw_limit"
          "pf_CuOptDestroyDeclarationsReturnNothing=destroy_decls")
    string(REPLACE "=" ";" pf_cuopt_rule_pair "${pf_cuopt_rule}")
    list(GET pf_cuopt_rule_pair 0 pf_cuopt_rule_name)
    list(GET pf_cuopt_rule_pair 1 pf_cuopt_rule_case)
    add_test(NAME ${pf_cuopt_rule_name} COMMAND pf_EngineCuOpt_Loader_Tests ${pf_cuopt_rule_case})
    set_tests_properties(${pf_cuopt_rule_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  # The engines' answers as the caller sees them: CBC publishes its point onto the caller's model; a raw cuOpt objective
  # the library did not return is absent; a refused solve leaves an empty result. Built from the engine layer's sources
  # on the loader units' link line; the cuOpt cases are given the stubs' paths.
  foreach(pf_engine_answer_target pf_EngineCbcCaller_Tests pf_CuOptRawObservation_Tests pf_RefusedSolveResult_Tests
          pf_CuOptMip_Tests)
    add_executable(${pf_engine_answer_target}
      tests/unit/${pf_engine_answer_target}.cpp
      pf_SolverEngine.cpp
      pf_Engine_Clp.cpp
      pf_Engine_Cbc.cpp
      pf_Engine_Symphony.cpp
      pf_Engine_Highs.cpp
      pf_Engine_CuOpt.cpp
    )
    target_compile_features(${pf_engine_answer_target} PRIVATE cxx_std_17)
    target_include_directories(${pf_engine_answer_target}
      PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${COIN_OR_INCLUDE_DIR}
        ${HIGHS_INCLUDE_DIR}
    )
    target_link_libraries(${pf_engine_answer_target}
      PRIVATE
        pf_problem_input
        ${coinor_rmp_libs}
        ${COIN_OR_LIB_DIR}/libOsiClp.so
        ${COIN_OR_LIB_DIR}/libClp.so
        ${COIN_OR_LIB_DIR}/libCgl.so
        ${COIN_OR_LIB_DIR}/libOsi.so
        ${HIGHS_LIBRARY}
        ${CMAKE_DL_LIBS}
    )
  endforeach()
  add_dependencies(pf_CuOptRawObservation_Tests cuopt_stub cuopt_stub_zero)
  add_dependencies(pf_RefusedSolveResult_Tests cuopt_stub)
  add_test(NAME pf_CbcPublishesOntoTheCallersModel COMMAND pf_EngineCbcCaller_Tests)
  add_test(NAME pf_RawCuOptUnreadObjectiveIsAbsent
    COMMAND pf_CuOptRawObservation_Tests "$<TARGET_FILE:cuopt_stub>" "$<TARGET_FILE:cuopt_stub_zero>")
  add_test(NAME pf_RefusedSolveLeavesAnEmptyResult COMMAND pf_RefusedSolveResult_Tests "$<TARGET_FILE:cuopt_stub>")
  set_tests_properties(pf_CbcPublishesOntoTheCallersModel pf_RawCuOptUnreadObjectiveIsAbsent
    pf_RefusedSolveLeavesAnEmptyResult PROPERTIES LABELS "unit;fast;public")

  # THE ADAPTER'S INTEGER SOLVE (pf_Engine_CuOpt::solveMipRaw) and the product's check of its point (pf_MipPointCheck.h):
  # through the stub's integer model, the LP-only stub, and the installed cuOpt, whose case reads PF_CUOPT_LIB and
  # skips (77) where the probe does not pass or the library has no integer interface.
  add_dependencies(pf_CuOptMip_Tests cuopt_stub cuopt_stub_lp)
  add_test(NAME pf_CuOptMipPointIsHandedBackAndAdmitted COMMAND pf_CuOptMip_Tests stub "$<TARGET_FILE:cuopt_stub>")
  add_test(NAME pf_CuOptMipNeedsTheIntegerInterface COMMAND pf_CuOptMip_Tests no_interface "$<TARGET_FILE:cuopt_stub_lp>")
  add_test(NAME pf_CuOptMipIsNotSolvedWithoutItsLimit COMMAND pf_CuOptMip_Tests limit "$<TARGET_FILE:cuopt_stub>")
  add_test(NAME pf_CuOptMipSolvesOnTheDevice COMMAND pf_CuOptMip_Tests gpu)
  set_tests_properties(pf_CuOptMipPointIsHandedBackAndAdmitted pf_CuOptMipNeedsTheIntegerInterface
    pf_CuOptMipIsNotSolvedWithoutItsLimit PROPERTIES LABELS "unit;fast;public")
  set_tests_properties(pf_CuOptMipSolvesOnTheDevice PROPERTIES LABELS "unit;fast;public;cuopt" TIMEOUT 300 SKIP_RETURN_CODE 77)

  # THE ROOT'S START ACROSS REVISIONS (pf_RootStart.h): on the fused LP of the x_lp row's root
  # (tests/fixtures/root_warm/) and its data revisions, and through the stubs. The installed cuOpt's case reads
  # PF_CUOPT_LIB and skips (77) where its probe does not pass.
  add_executable(pf_RootWarmStart_Tests
    tests/unit/pf_RootWarmStart_Tests.cpp
    pf_RootStart.cpp
    pf_OracleEngine.cpp
    pf_EngineContract.cpp
    ${pf_engine_seam_sources}
  )
  target_compile_features(pf_RootWarmStart_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_RootWarmStart_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
      ${HIGHS_INCLUDE_DIR}
  )
  target_link_libraries(pf_RootWarmStart_Tests
    PRIVATE
      pf_problem_input
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
      ${COIN_OR_LIB_DIR}/libCgl.so
      ${COIN_OR_LIB_DIR}/libOsi.so
      ${HIGHS_LIBRARY}
      ${CMAKE_DL_LIBS}
  )
  add_dependencies(pf_RootWarmStart_Tests cuopt_stub cuopt_stub_zero cuopt_stub_throws)
  set(pf_root_warm_fixture "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/root_warm/x_lp_root_fused.mps.gz")
  add_test(NAME pf_RootStartWarmOnlyForADataChange COMMAND pf_RootWarmStart_Tests decide "${pf_root_warm_fixture}")
  add_test(NAME pf_RootStartPatchedLpIsTheLoadedLp COMMAND pf_RootWarmStart_Tests patch "${pf_root_warm_fixture}")
  add_test(NAME pf_RootStartWarmAndColdAdmitTheSameAnswer COMMAND pf_RootWarmStart_Tests exact "${pf_root_warm_fixture}")
  add_test(NAME pf_RootStartWarmExactSolveThatFailsIsSolvedCold COMMAND pf_RootWarmStart_Tests warm_fail "${pf_root_warm_fixture}")
  add_test(NAME pf_RootStartHandsCuOptThePointThroughTheSetters
    COMMAND pf_RootWarmStart_Tests stub "$<TARGET_FILE:cuopt_stub>" "$<TARGET_FILE:cuopt_stub_zero>")
  add_test(NAME pf_RootStartCorruptedWarmPointIsAnsweredCold COMMAND pf_RootWarmStart_Tests corrupt "$<TARGET_FILE:cuopt_stub>")
  add_test(NAME pf_RootLpEngineThatThrowsIsAnsweredByTheExactEngine
    COMMAND pf_RootWarmStart_Tests threw "$<TARGET_FILE:cuopt_stub_throws>")
  add_test(NAME pf_RootStartWarmGpuAdmitsTheColdAnswer COMMAND pf_RootWarmStart_Tests gpu "${pf_root_warm_fixture}")
  add_test(NAME pf_RootStartGpuResumesFromItsOwnAnswer COMMAND pf_RootWarmStart_Tests gpu_own "${pf_root_warm_fixture}")
  add_test(NAME pf_RootStartUnchangedRevisionCarriesTheKeptAnswer COMMAND pf_RootWarmStart_Tests unchanged "${pf_root_warm_fixture}")
  set_tests_properties(pf_RootStartWarmOnlyForADataChange pf_RootStartPatchedLpIsTheLoadedLp
    pf_RootStartWarmAndColdAdmitTheSameAnswer pf_RootStartHandsCuOptThePointThroughTheSetters
    pf_RootStartCorruptedWarmPointIsAnsweredCold pf_RootStartUnchangedRevisionCarriesTheKeptAnswer
    pf_RootStartWarmExactSolveThatFailsIsSolvedCold pf_RootLpEngineThatThrowsIsAnsweredByTheExactEngine
    PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
  set_tests_properties(pf_RootStartWarmGpuAdmitsTheColdAnswer pf_RootStartGpuResumesFromItsOwnAnswer
    PROPERTIES LABELS "unit;fast;public;cuopt" TIMEOUT 300 SKIP_RETURN_CODE 77)

  # THE ROOT'S FUSED MIP ON THE GPU (pf_OracleMipEngine.h): the engine's point checked and admitted with no proof and no
  # bound, or refused (the test hook PF_TEST_FAULT_MIP_POINT, set by the test itself) with CBC answering as it does
  # alone; an engine that fails or gives no point answered by CBC the same way. Through the stub's integer model and
  # the LP-only stub; the installed cuOpt's cases skip (77) where cuOpt cannot solve an integer model here.
  add_executable(pf_OracleMipEngine_Tests
    tests/unit/pf_OracleMipEngine_Tests.cpp
    pf_OracleMipEngine.cpp
    pf_OracleMip.cpp
    pf_RootStart.cpp
    pf_OracleEngine.cpp
    pf_EngineContract.cpp
    ${pf_engine_seam_sources}
  )
  target_compile_features(pf_OracleMipEngine_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_OracleMipEngine_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
      ${HIGHS_INCLUDE_DIR}
  )
  target_link_libraries(pf_OracleMipEngine_Tests
    PRIVATE
      pf_problem_input
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
      ${COIN_OR_LIB_DIR}/libCgl.so
      ${COIN_OR_LIB_DIR}/libOsi.so
      ${HIGHS_LIBRARY}
      ${CMAKE_DL_LIBS}
  )
  add_dependencies(pf_OracleMipEngine_Tests cuopt_stub cuopt_stub_lp cuopt_stub_throws)
  add_test(NAME pf_RootMipEnginePointIsAdmittedWithoutProof COMMAND pf_OracleMipEngine_Tests admitted "$<TARGET_FILE:cuopt_stub>")
  add_test(NAME pf_RootMipFractionalEnginePointIsAnsweredByCbc COMMAND pf_OracleMipEngine_Tests fractional "$<TARGET_FILE:cuopt_stub>")
  add_test(NAME pf_RootMipRowBeyondEnginePointIsAnsweredByCbc COMMAND pf_OracleMipEngine_Tests row "$<TARGET_FILE:cuopt_stub>")
  add_test(NAME pf_RootMipFailedEngineIsAnsweredByCbc COMMAND pf_OracleMipEngine_Tests failed "$<TARGET_FILE:cuopt_stub>")
  add_test(NAME pf_RootMipEngineWithoutIntegerInterfaceIsAnsweredByCbc
    COMMAND pf_OracleMipEngine_Tests no_interface "$<TARGET_FILE:cuopt_stub_lp>")
  add_test(NAME pf_RootMipUnavailableEngineIsAnsweredByCbc COMMAND pf_OracleMipEngine_Tests unavailable "$<TARGET_FILE:cuopt_stub>")
  add_test(NAME pf_RootMipEngineThatThrowsIsAnsweredByCbc COMMAND pf_OracleMipEngine_Tests threw "$<TARGET_FILE:cuopt_stub_throws>")
  add_test(NAME pf_RootMipDevicePointIsAdmitted COMMAND pf_OracleMipEngine_Tests gpu)
  add_test(NAME pf_RootMipAlteredDevicePointIsAnsweredByCbc COMMAND pf_OracleMipEngine_Tests gpu_fractional)
  set_tests_properties(pf_RootMipEnginePointIsAdmittedWithoutProof pf_RootMipFractionalEnginePointIsAnsweredByCbc
    pf_RootMipRowBeyondEnginePointIsAnsweredByCbc pf_RootMipFailedEngineIsAnsweredByCbc
    pf_RootMipEngineWithoutIntegerInterfaceIsAnsweredByCbc pf_RootMipUnavailableEngineIsAnsweredByCbc
    pf_RootMipEngineThatThrowsIsAnsweredByCbc PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  set_tests_properties(pf_RootMipDevicePointIsAdmitted pf_RootMipAlteredDevicePointIsAnsweredByCbc
    PROPERTIES LABELS "unit;fast;public;cuopt" TIMEOUT 300 SKIP_RETURN_CODE 77)

  # THE STUB PATH REACHES THE INVENTORY TARGETS TOO.
  #
  # DELTAS (5) items 3 and 7 require the converted cuopt/gpu cases to pin BOTH
  # branches -- the refusal AND the acceptance -- and the accepting branch needs
  # a loadable library. pf_RefusalInventory_Tests and pf_VerbAttachment_Tests
  # are PF_BUILD_UNIT_TESTS artefacts, pf_RefusalInventory_Engines_Tests a
  # PF_BUILD_PROBLEM_INPUT_TESTS one, and none otherwise depends on the tools
  # option, so the definition is added HERE, from inside the we/e block, only
  # when both options are on -- and to the third only where its own option has
  # defined it, so that every combination of the options configures. Each test
  # #ifdef-s on PF_CUOPT_STUB_PATH and states in-file that a unit-tests-only
  # configure pins the refusing branch alone -- so a narrower configure loses a
  # case rather than silently reporting a pass it did not earn.
  target_compile_definitions(pf_RefusalInventory_Tests
    PRIVATE PF_CUOPT_STUB_PATH="$<TARGET_FILE:cuopt_stub>")
  add_dependencies(pf_RefusalInventory_Tests cuopt_stub)

  target_compile_definitions(pf_VerbAttachment_Tests
    PRIVATE PF_CUOPT_STUB_PATH="$<TARGET_FILE:cuopt_stub>")
  add_dependencies(pf_VerbAttachment_Tests cuopt_stub)

  if(TARGET pf_RefusalInventory_Engines_Tests)
    target_compile_definitions(pf_RefusalInventory_Engines_Tests
      PRIVATE PF_CUOPT_STUB_PATH="$<TARGET_FILE:cuopt_stub>")
    add_dependencies(pf_RefusalInventory_Engines_Tests cuopt_stub)
  endif()
endif()

#---------------------------------------------------------------------------
# THE CATALOG.
#
# SQLite-backed persistence of problem documents as immutable, content-hashed,
# parent-linked revisions, with exact-ID, tag, and full-text retrieval.
#
# PLACEMENT. pf_catalog links SQLite, and the SQLITE3_* variables exist only
# after the pkg_check_modules() call that runs BELOW PF_PROBLEM_INPUT_ONLY's
# early return -- so unlike the two refusal-inventory targets above, these
# three CANNOT be registered before that return. They live here, in the full
# configure, which is the configure build-tests uses.
#
# NO RUNTIME PATH CHANGES. Nothing here is linked into the five service
# executables or into pf_App: the catalog is a library, a scripting tool, and
# a unit target. The pf CLI drives it.
add_library(pf_catalog STATIC pf_Catalog.cpp)
target_compile_features(pf_catalog PUBLIC cxx_std_17)
target_include_directories(pf_catalog
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${SQLITE3_INCLUDE_DIRS}
)
target_link_directories(pf_catalog PUBLIC ${SQLITE3_LIBRARY_DIRS})
# pf_problem_input is PUBLIC because pf_Catalog.h's callers speak in the
# codec's own vocabulary; SQLite is PUBLIC because the unit target goes AROUND
# the library with raw sqlite3 to prove the immutability triggers fire.
target_link_libraries(pf_catalog PUBLIC pf_problem_input ${SQLITE3_LIBRARIES})
if(SQLITE3_CFLAGS_OTHER)
  target_compile_options(pf_catalog PRIVATE ${SQLITE3_CFLAGS_OTHER})
endif()
if(SQLITE3_LDFLAGS_OTHER)
  target_link_options(pf_catalog PRIVATE ${SQLITE3_LDFLAGS_OTHER})
endif()

# The scripting front end. Thin by design: the pf CLI is the full one.
add_executable(pf_CatalogTool pf_CatalogTool.cpp)
target_compile_features(pf_CatalogTool PRIVATE cxx_std_17)
target_link_libraries(pf_CatalogTool PRIVATE pf_catalog)

# Either test option is enough to want the suite, and either one has already
# called enable_testing() by the time control reaches here.
if(PF_BUILD_UNIT_TESTS OR PF_BUILD_PROBLEM_INPUT_TESTS)
  add_executable(pf_Catalog_Tests tests/unit/pf_Catalog_Tests.cpp)
  target_compile_features(pf_Catalog_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_Catalog_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_Catalog_Tests PRIVATE pf_catalog)
  # The suite enumerates every *.problem.json under tests/fixtures/ at run
  # time, so it needs the source tree rather than a copied fixture directory.
  target_compile_definitions(pf_Catalog_Tests
    PRIVATE PF_CATALOG_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

  add_test(NAME pf_Catalog COMMAND pf_Catalog_Tests)
  set_tests_properties(pf_Catalog PROPERTIES LABELS "unit;fast;public")
  # Rules of the catalog's reads and writes, each a named test: a repeated tag,
  # a read that stops before its end, an export whose flush fails, the single
  # read of an ingested document.
  add_executable(pf_CatalogRules_Tests tests/unit/pf_CatalogRules_Tests.cpp)
  target_compile_features(pf_CatalogRules_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_CatalogRules_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_CatalogRules_Tests PRIVATE pf_catalog Threads::Threads)
  foreach(pf_catalog_rule
      "pf_CatalogSearchKeepsARepeatedTag:repeated_tag"
      "pf_CatalogReadsToTheEnd:read_to_the_end"
      "pf_CatalogExportFailsWhenItsFileFails:export_close"
      "pf_CatalogIngestReadsItsDocumentOnce:single_read"
      "pf_CatalogRefusesAnUnstableApplicationId:unstable_id")
    string(REPLACE ":" ";" pf_catalog_pair "${pf_catalog_rule}")
    list(GET pf_catalog_pair 0 pf_catalog_name)
    list(GET pf_catalog_pair 1 pf_catalog_case)
    add_test(NAME ${pf_catalog_name} COMMAND pf_CatalogRules_Tests ${pf_catalog_case})
    set_tests_properties(${pf_catalog_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()
endif()

#---------------------------------------------------------------------------
# THE FRONT END: pf_Conductor and the pf CLI.
#
# PLACEMENT, for the catalog's reason above: both targets link
# pf_catalog, which links SQLite, and the SQLITE3_* variables exist only below
# PF_PROBLEM_INPUT_ONLY's early return.
#
# NO DDS, DELIBERATELY.  Neither target links OpenDDS, and neither creates a
# participant.  run.submit and run.command exec the STAGED pf_App, because
# pf_Submit_Flow::run() ends every path with
# TheServiceParticipant->shutdown(), which is a process-global, one-way
# shutdown that a resident daemon cannot survive.  The reasoning is recorded in
# full in the header of pf_Conductor.h and in
# docs/design/conductor_control_api.md section 3.
#
# pf_App and the five services are not relinked or recompiled by anything in
# this block.
add_library(pf_conductor_api STATIC pf_Conductor_ControlApi.cpp)
target_compile_features(pf_conductor_api PUBLIC cxx_std_17)
target_include_directories(pf_conductor_api PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# pf_problem_input is PUBLIC because the control API's own vocabulary is
# pf_JsonValue: a caller cannot use the header without it.
target_link_libraries(pf_conductor_api PUBLIC pf_problem_input)

add_library(pf_conductor STATIC pf_Conductor.cpp)
target_compile_features(pf_conductor PUBLIC cxx_std_17)
target_include_directories(pf_conductor PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(pf_conductor PUBLIC pf_conductor_api pf_catalog)
# The library form is the one WITHOUT main(), so the unit suite can link the
# dispatcher directly.  The daemon below compiles the same translation unit
# with main() enabled rather than carrying a second source file that would hold
# four lines and one more place to drift.
target_compile_definitions(pf_conductor PUBLIC PF_CONDUCTOR_NO_MAIN)

add_executable(pf_Conductor pf_Conductor.cpp)
target_compile_features(pf_Conductor PRIVATE cxx_std_17)
target_link_libraries(pf_Conductor PRIVATE pf_conductor_api pf_catalog)

# The thin front end.  The binary is named `pf`; the source keeps the tree's
# pf_* convention.
add_executable(pf pf_Cli.cpp)
target_compile_features(pf PRIVATE cxx_std_17)
target_link_libraries(pf PRIVATE pf_conductor_api)

if(PF_BUILD_UNIT_TESTS OR PF_BUILD_PROBLEM_INPUT_TESTS)
  add_executable(pf_Conductor_Tests tests/unit/pf_Conductor_Tests.cpp)
  target_compile_features(pf_Conductor_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_Conductor_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_Conductor_Tests PRIVATE pf_conductor)

  add_test(NAME pf_Conductor COMMAND pf_Conductor_Tests)
  set_tests_properties(pf_Conductor PROPERTIES LABELS "unit;fast;public")

  # A stop requested from another thread: the flag it sets is an atomic one (access control off for this one file).
  add_executable(pf_ConductorStopFlag_Tests tests/unit/pf_ConductorStopFlag_Tests.cpp)
  target_compile_features(pf_ConductorStopFlag_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ConductorStopFlag_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_ConductorStopFlag_Tests PRIVATE pf_conductor)
  set_source_files_properties(tests/unit/pf_ConductorStopFlag_Tests.cpp
                              PROPERTIES COMPILE_OPTIONS "-fno-access-control")
  add_test(NAME pf_ConductorStopFlagIsAtomic COMMAND pf_ConductorStopFlag_Tests)
  set_tests_properties(pf_ConductorStopFlagIsAtomic PROPERTIES LABELS "unit;fast;public")

  # The conductor's named cases: a run in flight is addressable; a run never
  # reads an earlier run's result; a regular file at the socket path stays; a
  # campaign ends on a stop; under a deployment, a file submission runs its own
  # copy and another application keeps its placements.
  foreach(pf_conductor_rule
      "pf_RunInFlightIsAddressable:serving_loop"
      "pf_RunNeverReadsAnEarlierRunsResult:earlier_result"
      "pf_ControlSocketNeverRemovesAFile:regular_socket_path"
      "pf_CampaignEndsOnAStop:campaign_stop"
      "pf_FileSubmissionLeavesAuthorsDocument:file_copy"
      "pf_PlacementRewriteIsForItsOwnDeployment:other_application"
      "pf_StopNeverEndsTheStopper:stop_closed_stdin"
      "pf_StoredDocumentWhateverItsName:stored_document"
      "pf_ExistingDirectoryKeepsItsMode:existing_directory"
      "pf_ConductorPathsAreMadeAbsolute:relative_paths"
      "pf_SpecValidateShowsItsReasons:validate_reasons"
      "pf_OneSubmissionAtATime:one_submission"
      "pf_AnswerOnDiskBesideACrashIsTheRunsAnswer:answer_beside_crash"
      "pf_CrashedRunReadsByTheApplicationsExitRules:crash_by_app_rules"
      "pf_CampaignWaitsForARunInFlight:campaign_held"
      "pf_RunKeepsItsEnvelopes:run_envelopes"
      "pf_RunCarriesItsProofWord:run_proof_word"
      "pf_PingStatesTheConductorsSettings:ping_settings"
      "pf_ResultsOfNothingAreNotFound:results_not_found")
    string(REPLACE ":" ";" pf_conductor_pair "${pf_conductor_rule}")
    list(GET pf_conductor_pair 0 pf_conductor_name)
    list(GET pf_conductor_pair 1 pf_conductor_case)
    add_test(NAME ${pf_conductor_name} COMMAND pf_Conductor_Tests ${pf_conductor_case})
    set_tests_properties(${pf_conductor_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()
endif()

#---------------------------------------------------------------------------
# DEPLOYMENT: the plan resolver and the process supervisor.
#
# THIS BLOCK LINKS OpenDDS into exactly ONE target, the supervisor's own test
# binary, and only so that
# THE PROBE can be measured rather than argued.  See the header of
# tests/unit/pf_Conductor_Supervisor_Tests.cpp and
# docs/design/deployment_supervisor.md.
#
# pf_conductor_deployplan and pf_conductor_supervisor themselves are DDS-FREE,
# exactly as the front end's targets are: the supervisor spawns, stages, waits on
# files its own children write, and drains -- none of which needs a
# participant.  Nothing here is linked into pf_App or into the five services.
# The deploy PROFILE reader lives beside the plan it feeds --
# DDS-free, pf_Json and std only (pf_Conductor_DeployProfile.h).
add_library(pf_conductor_deployplan STATIC
  pf_Conductor_DeployPlan.cpp
  pf_Conductor_DeployProfile.cpp)
target_compile_features(pf_conductor_deployplan PUBLIC cxx_std_17)
target_include_directories(pf_conductor_deployplan PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(pf_conductor_deployplan PUBLIC pf_problem_input)

# The profile reader's and the placed plan's unit -- the `local`
# plan byte for byte a captured baseline's, a two-host plan with
# every field, each profile error by name. The fixture it plans is wb002's
# spawn document, read from the source tree with no resource resolved.
if(PF_BUILD_UNIT_TESTS OR PF_BUILD_PROBLEM_INPUT_TESTS)
  add_executable(pf_Conductor_DeployProfile_Tests
    tests/unit/pf_Conductor_DeployProfile_Tests.cpp)
  target_compile_features(pf_Conductor_DeployProfile_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_Conductor_DeployProfile_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_Conductor_DeployProfile_Tests PRIVATE pf_conductor_deployplan)
  target_compile_definitions(pf_Conductor_DeployProfile_Tests
    PRIVATE PF_DEPLOYPROFILE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

  add_test(NAME pf_Conductor_DeployProfile COMMAND pf_Conductor_DeployProfile_Tests)
  set_tests_properties(pf_Conductor_DeployProfile PROPERTIES LABELS "unit;fast;public")
  # A conductor's life is in its deploy ids: two lives given one process id form two ids.
  add_test(NAME pf_DeployIdCarriesTheConductorsLife COMMAND pf_Conductor_DeployProfile_Tests deploy_id_life)
  set_tests_properties(pf_DeployIdCarriesTheConductorsLife PROPERTIES LABELS "unit;fast;public")
endif()

# THE CHILD MODULE -- the private copy, the spawn through
# stdbuf, the identity check, the drain's stages and the pid record, extracted
# from the supervisor and shared with pf_Launch so the two cannot drift
# (pf_Conductor_Child.h). DDS-free.
add_library(pf_conductor_child STATIC pf_Conductor_Child.cpp)
target_compile_features(pf_conductor_child PUBLIC cxx_std_17)
target_include_directories(pf_conductor_child PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(pf_conductor_child PUBLIC pf_problem_input)

add_library(pf_conductor_supervisor STATIC pf_Conductor_Supervisor.cpp)
target_compile_features(pf_conductor_supervisor PUBLIC cxx_std_17)
target_include_directories(pf_conductor_supervisor PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(pf_conductor_supervisor PUBLIC pf_conductor_deployplan pf_conductor_child)

# pf_Launch -- the parent of one service on its host,
# the remote command of the `ssh` provider and the child of the `launch`
# provider. Built beside pf_Conductor into build/, NOT staged into a service
# directory (refresh.sh does not copy it). No DDS, no ORB.
add_executable(pf_Launch pf_Launch.cpp)
target_compile_features(pf_Launch PRIVATE cxx_std_17)
target_link_libraries(pf_Launch PRIVATE pf_conductor_child)

if(PF_BUILD_UNIT_TESTS OR PF_BUILD_PROBLEM_INPUT_TESTS)
  # Drives the built pf_Launch as a child with pipes: spawn, started, status,
  # term (the token path), kill, EOF under drain and under keep, the socket,
  # --probe, --attach with a replay from an offset, --drain, the record.
  add_executable(pf_Launch_Tests tests/unit/pf_Launch_Tests.cpp)
  target_compile_features(pf_Launch_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_Launch_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_Launch_Tests PRIVATE pf_conductor_child)
  target_compile_definitions(pf_Launch_Tests
    PRIVATE PF_LAUNCH_BINARY="$<TARGET_FILE:pf_Launch>")
  add_dependencies(pf_Launch_Tests pf_Launch)

  add_test(NAME pf_Launch COMMAND pf_Launch_Tests)
  set_tests_properties(pf_Launch PROPERTIES LABELS "unit;fast;public")

  # The launcher's named cases: the final drain's bound; a client that stops
  # reading loses the bridge, not the launcher.
  foreach(pf_launch_rule
      "pf_LauncherFinalDrainIsBounded:final_drain"
      "pf_LauncherOutlivesASilentReader:silent_reader"
      "pf_LauncherSocketIsTheRunDirectoryAsGiven:linked_path"
      "pf_AttachClientHearsItsCommandsUnderOutput:attach_commands")
    string(REPLACE ":" ";" pf_launch_pair "${pf_launch_rule}")
    list(GET pf_launch_pair 0 pf_launch_name)
    list(GET pf_launch_pair 1 pf_launch_case)
    add_test(NAME ${pf_launch_name} COMMAND pf_Launch_Tests ${pf_launch_case})
    set_tests_properties(${pf_launch_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  # Rules that hold across processes and builds: the atomic JSON write's own
  # temporary; the build stamp's one length.
  add_executable(pf_ProcessRules_Tests tests/unit/pf_ProcessRules_Tests.cpp)
  target_compile_features(pf_ProcessRules_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ProcessRules_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_ProcessRules_Tests PRIVATE pf_problem_input)
  foreach(pf_process_rule
      "pf_JsonAtomicWriteHasItsOwnTemporary:json_tmp"
      "pf_BuildStampHasOneLength:build_stamp")
    string(REPLACE ":" ";" pf_process_pair "${pf_process_rule}")
    list(GET pf_process_pair 0 pf_process_name)
    list(GET pf_process_pair 1 pf_process_case)
    add_test(NAME ${pf_process_name} COMMAND pf_ProcessRules_Tests ${pf_process_case})
    set_tests_properties(${pf_process_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()
endif()

target_link_libraries(pf_conductor PUBLIC pf_conductor_supervisor)
target_link_libraries(pf_Conductor PRIVATE pf_conductor_supervisor)

if(PF_BUILD_UNIT_TESTS OR PF_BUILD_PROBLEM_INPUT_TESTS)
  add_executable(pf_Conductor_Supervisor_Tests
    tests/unit/pf_Conductor_Supervisor_Tests.cpp
    pf_Domain.cpp
    pf_Participant.cpp
    pf_Publisher.cpp
    pf_ServiceStatus_Writer.cpp
    pf_Subscriber.cpp
    pf_Topic.cpp
  )
  target_compile_features(pf_Conductor_Supervisor_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_Conductor_Supervisor_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  # PF_SUPERVISOR_DDS_PROBE compiles THE PROBE in.  The probe forks its own
  # DCPSInfoRepo on a scratch port in a scratch directory and reaps it, so it
  # touches no lane's domain and launches nothing by hand.
  target_compile_definitions(pf_Conductor_Supervisor_Tests
    PRIVATE
      PF_SUPERVISOR_DDS_PROBE
      # Probe Q2 stages REAL service directories out of the source tree, the
      # same way every harness does, and never writes to them.
      PF_SUPERVISOR_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
  OPENDDS_TARGET_SOURCES(pf_Conductor_Supervisor_Tests Messenger.idl)
  target_link_libraries(pf_Conductor_Supervisor_Tests
    PRIVATE pf_conductor_supervisor ${opendds_libs})

  # TWO TESTS, ONE BINARY, AND THAT IS A MEASUREMENT RATHER THAN A STYLE
  # CHOICE.  OpenDDS's TheServiceParticipant is a process-global singleton
  # whose InfoRepo endpoint is set by the FIRST
  # TheParticipantFactoryWithArgs call, so a single process cannot host two
  # probes against two scratch repos -- the second fails with "No usable
  # profile in IOR" (measured).  The split
  # is therefore that measurement, made executable.
  add_test(NAME pf_Conductor_Supervisor
    COMMAND pf_Conductor_Supervisor_Tests --q1-only)
  set_tests_properties(pf_Conductor_Supervisor
    PROPERTIES LABELS "unit;integration;public" TIMEOUT 300)

  # The deployment's named cases: a discovered binding keeps the author's
  # query; a binding's actions are written together; an auto arm of several
  # processes is started whole; a participant never created is never deleted.
  foreach(pf_deploy_rule
      "pf_DiscoveredPlacementKeepsAuthorsQuery:discover_keeps_query"
      "pf_DeploymentPlacementCountsEveryProcess:binding_count"
      "pf_AutoArmStartsEveryProcess:auto_arm"
      "pf_ParticipantNeverCreatedIsNotDeleted:participant_never_created"
      "pf_StagingRefusesDestinationOverSource:stage_not_source"
      "pf_StagingNeverWritesThroughSymlink:stage_not_through_link"
      "pf_FailedConductorWriteIsReported:stage_write_checked"
      "pf_SpawnedCopyIsComparedWithItsTemplate:stage_copy_compared"
      "pf_KillAndReapRecordsTheRealExit:kill_and_reap")
    string(REPLACE ":" ";" pf_deploy_pair "${pf_deploy_rule}")
    list(GET pf_deploy_pair 0 pf_deploy_name)
    list(GET pf_deploy_pair 1 pf_deploy_case)
    add_test(NAME ${pf_deploy_name} COMMAND pf_Conductor_Supervisor_Tests --case ${pf_deploy_case})
    set_tests_properties(${pf_deploy_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  add_test(NAME pf_Conductor_Supervisor_Probe
    COMMAND pf_Conductor_Supervisor_Tests --q2-only)
  set_tests_properties(pf_Conductor_Supervisor_Probe
    PROPERTIES LABELS "integration;public" TIMEOUT 300)

  # The Q1 probe under the chaos knob -- the same binary and
  # arguments as pf_Conductor_Supervisor, with its status reader created
  # 500 ms after its writer; the wait for both sides of the match is what
  # still delivers the first write.
  add_test(NAME pf_Conductor_Supervisor_Probe_Chaos
    COMMAND pf_Conductor_Supervisor_Tests --q1-only)
  set_tests_properties(pf_Conductor_Supervisor_Probe_Chaos
    PROPERTIES LABELS "unit;integration;public" TIMEOUT 300
               ENVIRONMENT "PF_CHAOS=delay_match_ms:500")
endif()

#---------------------------------------------------------------------------
# REPEATED EXECUTION AND OBSERVATION.
#
# The runSpec executor, the results plane and the log router.  BOTH new
# libraries are DDS-FREE, and deliberately so:
#
#   pf_conductor_runscheduler is a PURE decision engine whose clock is an
#   argument, so the whole tick / overlap / stop matrix is a unit test with a
#   fake clock rather than a lane that waits out real seconds.
#
#   pf_conductor_logrouter reads files the supervisor already captures.  It
#   starts nothing and owns no stream, so it needs neither DDS nor a process.
#
# The RESULTS PLANE needs no DDS either, and that is a MEASUREMENT rather than
# a convenience: the supervisor's probe establishes that TheServiceParticipant pins
# the first InfoRepo endpoint for process life and that PF_SERVICE_STATUS is
# silent on healthy paths, so an in-conductor results reader is dead twice
# over.  Ingestion is therefore exec-based -- the conductor parses the run
# directory's own results documents -- and lives inside pf_conductor.
#
# pf_App and the five services are not relinked or recompiled by anything in
# this block.
add_library(pf_conductor_runscheduler STATIC pf_Conductor_RunScheduler.cpp)
target_compile_features(pf_conductor_runscheduler PUBLIC cxx_std_17)
target_include_directories(pf_conductor_runscheduler PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# pf_problem_input is PUBLIC because the scheduler's vocabulary IS pf_RunSpec.
target_link_libraries(pf_conductor_runscheduler PUBLIC pf_problem_input)

add_library(pf_conductor_logrouter STATIC pf_Conductor_LogRouter.cpp)
target_compile_features(pf_conductor_logrouter PUBLIC cxx_std_17)
target_include_directories(pf_conductor_logrouter PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(pf_conductor_logrouter PUBLIC pf_problem_input)

target_link_libraries(pf_conductor PUBLIC pf_conductor_runscheduler pf_conductor_logrouter)
target_link_libraries(pf_Conductor PRIVATE pf_conductor_runscheduler pf_conductor_logrouter)

# THE RESULTS TYPES ARE CONSUMED, NOT RESTATED.  Ingestion parses the run's own
# results documents with the scope helpers pf_Results_Types.h already defines
# (pf_NodeIdFromScopePath and the scope vocabulary), so the conductor compiles
# that translation unit rather than restating the vocabulary in a second place
# where it could drift.  The file is DDS-free -- it includes only pf_Error.h and
# pf_Json.h -- so this adds no dependency to a target that had none.
target_sources(pf_conductor PRIVATE pf_Results_Types.cpp)
target_sources(pf_Conductor PRIVATE pf_Results_Types.cpp)

if(PF_BUILD_UNIT_TESTS OR PF_BUILD_PROBLEM_INPUT_TESTS)
  add_executable(pf_Conductor_RunScheduler_Tests
    tests/unit/pf_Conductor_RunScheduler_Tests.cpp)
  target_compile_features(pf_Conductor_RunScheduler_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_Conductor_RunScheduler_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_Conductor_RunScheduler_Tests PRIVATE pf_conductor_runscheduler)

  add_test(NAME pf_Conductor_RunScheduler COMMAND pf_Conductor_RunScheduler_Tests)
  set_tests_properties(pf_Conductor_RunScheduler PROPERTIES LABELS "unit;fast;public")

  add_executable(pf_Conductor_LogRouter_Tests
    tests/unit/pf_Conductor_LogRouter_Tests.cpp)
  target_compile_features(pf_Conductor_LogRouter_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_Conductor_LogRouter_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_Conductor_LogRouter_Tests PRIVATE pf_conductor_logrouter)

  add_test(NAME pf_Conductor_LogRouter COMMAND pf_Conductor_LogRouter_Tests)
  set_tests_properties(pf_Conductor_LogRouter PROPERTIES LABELS "unit;fast;public")
endif()

#---------------------------------------------------------------------------
# THE PROMPT PACK.
#
# THE ENGINE REGISTRY, LINKED READ-ONLY.  The `capabilities` verb reads the
# two surfaces that actually decide the answer, not a hand-kept engine list,
# and one of them is the engine backend registry.  This target wraps the
# engine layer's OWN source list -- ${pf_engine_seam_sources}, set in the
# engine seam's block above and READ here, never edited -- so there is one list
# of engine sources in the file rather than a second copy that could drift
# from it.  The link recipe is pf_SolverEngine_Tests', for the same reason
# that target states: a registry built against a different toolchain than the
# product is not reporting on the product.
#
# WHY IT IS PUBLIC ON pf_conductor_api.  capabilitiesDocument() lives in
# pf_Conductor_ControlApi.cpp, which every front-end target already pulls in
# for socketPath() and autostartDecision(), so the registry symbols have to
# resolve wherever that object does: pf, pf_Conductor, pf_conductor and the
# unit suite.  Stated here rather than discovered at link time.
#
# Nothing here is added to pf_App or to the five services; they compile these
# sources themselves.  This is what the FRONT END reads.
add_library(pf_engine_registry STATIC ${pf_engine_seam_sources})
target_compile_features(pf_engine_registry PUBLIC cxx_std_17)
target_include_directories(pf_engine_registry
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${COIN_OR_INCLUDE_DIR}
    ${HIGHS_INCLUDE_DIR}
)
target_link_libraries(pf_engine_registry
  PUBLIC
    ${coinor_rmp_libs}
    ${COIN_OR_LIB_DIR}/libOsiClp.so
    ${COIN_OR_LIB_DIR}/libClp.so
    ${COIN_OR_LIB_DIR}/libCgl.so
    ${COIN_OR_LIB_DIR}/libOsi.so
    ${HIGHS_LIBRARY}
)

target_link_libraries(pf_conductor_api PUBLIC pf_engine_registry)

# THE CONFORMANCE CORPUS.  One lane, three claims: the two assembler paths
# agree byte for byte, every golden validates through the REAL validator
# (pf_App --dry-run, which is what `pf spec validate` execs), and every
# adversarial refuses with its exact code at its exact JSON Pointer.  It runs
# no model and opens no socket to anything but its own conductor.
if(PF_BUILD_UNIT_TESTS OR PF_BUILD_PROBLEM_INPUT_TESTS)
  add_test(
    NAME pf_PromptPack_Conformance
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/promptpack/run_conformance.sh"
            --pf            "$<TARGET_FILE:pf>"
            --conductor     "$<TARGET_FILE:pf_Conductor>"
            --pf-app        "$<TARGET_FILE:pf_App>"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_PromptPack_Conformance PROPERTIES
    LABELS "integration;public"
    TIMEOUT 600)

  # THE PACK'S OWN CONTENT, each check on the tree's files: the assembler fails loudly on incomplete input or output, the
  # evaluation keys accept an equivalent decomposition shape, the nested-price golden's cost tells its modes apart, and
  # the patch examples name the committed base revision.
  # The first pf command of a new home, piped into another program, ends.
  add_test(NAME pf_FirstCommandReleasesItsOutput
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_FirstCommandReleasesItsOutput_Tests.py" "$<TARGET_FILE:pf>")
  set_tests_properties(pf_FirstCommandReleasesItsOutput PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # A prompt pack's manifest names files inside the pack only.
  add_test(NAME pf_PackPathsStayInThePack
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_PackPathsStayInThePack_Tests.py"
            "$<TARGET_FILE:pf>" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_PackPathsStayInThePack PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
  # The submission path refuses a spawn placement by saying what it is and what it needs.
  # An interrupt or a termination ends a lane runner.
  add_test(NAME pf_LaneInterruptEndsTheLane
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_LaneInterruptEndsTheLane_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_LaneInterruptEndsTheLane PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)
  add_test(NAME pf_SpawnFormRefusalSaysWhatItNeeds
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_SpawnFormRefusal_Tests.py"
            "$<TARGET_FILE:pf_App>" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_SpawnFormRefusalSaysWhatItNeeds PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # The deep gate reads a child's columns as its master does: a master's column the child declares in none of its rows.
  add_test(NAME pf_DeepGateAdmitsAMasterColumn
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_DeepGateAdmitsAMasterColumn_Tests.py"
            "$<TARGET_FILE:pf_App>" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_DeepGateAdmitsAMasterColumn PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
  # The deep gate sums a resource master's children's floors exactly: 1e16, -1 and -1e16 prove -1, not 0.
  add_test(NAME pf_DeepGateSumsChildFloorsExactly
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_DeepGateSumsChildFloorsExactly_Tests.py"
            "$<TARGET_FILE:pf_App>" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_DeepGateSumsChildFloorsExactly PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
  add_test(NAME pf_PackIoFailsLoudly
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/promptpack/pf_pack_io_test.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/promptpack/build_pack.sh")
  add_test(NAME pf_PackRefusesAPartialRead
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/promptpack/pf_build_pack_io.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME pf_EvaluationKeysAcceptAnEquivalentShape
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/promptpack/pf_shape_equivalence_test.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME pf_NestedPriceGoldenCostsItsModes
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/promptpack/pf_native_cost_oracle.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  add_executable(pf_PromptPackPatchRevision tests/promptpack/pf_PromptPackPatchRevision.cpp)
  target_compile_features(pf_PromptPackPatchRevision PRIVATE cxx_std_17)
  target_link_libraries(pf_PromptPackPatchRevision PRIVATE pf_problem_input)
  add_test(NAME pf_PatchExamplesNameTheCommittedRevision
    COMMAND pf_PromptPackPatchRevision "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_PackIoFailsLoudly pf_PackRefusesAPartialRead pf_EvaluationKeysAcceptAnEquivalentShape
    pf_NestedPriceGoldenCostsItsModes pf_PatchExamplesNameTheCommittedRevision PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)

  # THE SHIPPED EXAMPLES
  # CONFORM -- every example under examples/ dry-runs (no DDS entity, so the
  # fast suite) and none is left out: each problem with the source root it
  # needs, each update against the snapshot a live submission of the nested
  # example wrote (examples/nested_mixed/).
  add_test(
    NAME pf_Examples_Conformance
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/check_examples.sh"
            --pf-app "$<TARGET_FILE:pf_App>"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_Examples_Conformance PROPERTIES
    LABELS "integration;public"
    TIMEOUT 300)
endif()
# The speculative-farming unit targets.  Both are header-only
# and std-types-only by construction -- pf_SpeculationPrng.h and
# pf_ColumnVerifier.h include <cstdint>, <cstddef> and <vector> and nothing from
# this tree -- so neither target compiles a .cpp of the framework, links a
# vendor library, opens a socket, reads a document or creates a DDS participant:
# the arithmetic speculative farming rests on is testable on its own.
if(PF_BUILD_UNIT_TESTS)

  # THE GOLDEN VALUES of the two speculation streams.  The pfe006
  # hand mathematics quotes the numbers these functions produce and this target
  # asserts those same numbers, so the fixture's predictions and the code cannot
  # drift apart.
  add_executable(pf_SpeculationPrng_Tests
    tests/unit/pf_SpeculationPrng_Tests.cpp
  )
  target_compile_features(pf_SpeculationPrng_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_SpeculationPrng_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pf_SpeculationPrng COMMAND pf_SpeculationPrng_Tests)
  set_tests_properties(pf_SpeculationPrng PROPERTIES LABELS "unit;fast;public")

  # THE ADMISSION ARITHMETIC and its BOUNDARY.  pf_VerifyColumn is
  # the one place a column produced by a process the master does not trust
  # becomes a column the master will build a DecompVar from; its tolerance
  # boundary is asserted on both sides at several magnitudes.
  add_executable(pf_ColumnVerifier_Tests
    tests/unit/pf_ColumnVerifier_Tests.cpp
  )
  target_compile_features(pf_ColumnVerifier_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ColumnVerifier_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pf_ColumnVerifier COMMAND pf_ColumnVerifier_Tests)
  set_tests_properties(pf_ColumnVerifier PROPERTIES LABELS "unit;fast;public")

endif()

#---------------------------------------------------------------------------
# THE STAGING UNITS.
#
# pf_ZimplStaging carries the staging TEXT rules and pf_BlockPlan carries the
# name-to-block rules. Both were extracted from code that already ran: the
# text rules from the OverallProblem listener's DDS callback (the graph
# builder calls them instead of restating them), the block rules from
# pf_RmpService_Solver_Manager::genBlockFile()'s body. Both units are
# DDS-free and DIP-free, which is what makes them unit-testable and what lets
# the deep review (pf_DeepCheck) reach them without a constellation.
#
# THE TARGET SET IS DECIDED BY GREP, not by guess:
#
#   $ grep -rl "pf_ZimplStaging::" --include='*.cpp' .   ->  the listener,
#                                                            the graph builder
#   $ grep -rl "pf_BlockPlan::"    --include='*.cpp' .   ->  the RMP manager
#
# and then by which targets compile those three sources (this file's source
# lists):
#
#   pf_ZimplStaging.cpp -> pf_OvrService, pf_App,
#                          pf_VerbAttachment_Tests, pf_RefusalInventory_Tests
#   pf_BlockPlan.cpp    -> pf_RmpService
#
# pf_SubService calls NEITHER unit and gets neither source. The two existing
# test targets appear because they compile pf_ProblemGraph_Builder.cpp and
# would otherwise fail to link, which is the same reason the block above
# gives for pf_ResourceDrive.
#
# Added with target_sources() rather than by editing the existing source
# lists.
#---------------------------------------------------------------------------
target_sources(pf_OvrService PRIVATE
  pf_ZimplStaging.cpp
)
target_sources(pf_App PRIVATE
  pf_ZimplStaging.cpp
)
target_sources(pf_RmpService PRIVATE
  pf_BlockPlan.cpp
)

if(PF_BUILD_UNIT_TESTS)
  target_sources(pf_VerbAttachment_Tests PRIVATE
    pf_ZimplStaging.cpp
  )
  target_sources(pf_RefusalInventory_Tests PRIVATE
    pf_ZimplStaging.cpp
  )

  #-------------------------------------------------------------------------
  # The two unit-test targets.
  #
  # Neither links DDS, DIP or the Zimpl compiler: that is the point of the
  # separate unit and it is asserted by the link line rather than by prose. Both
  # find their fixtures through a compile definition, the way
  # pf_ZimplCompiler_Tests finds PF_ZIMPL_FIXTURE_DIR (its
  # target_compile_definitions()), so the tests are invariant to where CTest
  # launches them.
  #-------------------------------------------------------------------------
  add_executable(pf_ZimplStaging_Tests
    tests/unit/pf_ZimplStaging_Tests.cpp
    pf_ZimplStaging.cpp
  )
  target_compile_features(pf_ZimplStaging_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ZimplStaging_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pf_ZimplStaging COMMAND pf_ZimplStaging_Tests)
  add_test(NAME pf_StagingStripsAnIndentedInclude COMMAND pf_ZimplStaging_Tests indented_include)
  set_tests_properties(pf_StagingStripsAnIndentedInclude PROPERTIES LABELS "unit;fast;public")
  set_tests_properties(pf_ZimplStaging PROPERTIES LABELS "unit;fast;public")

  # The block generator is checked against the COMMITTED artifacts of two
  # different runtime captures -- pf003m's mid (M_rmp.tbl/.mps -> M_rmp.block)
  # and the pf002 seed pair -- so the oracle is a file the runtime itself
  # produced rather than a hand computation of the same rules.
  add_executable(pf_BlockPlan_Tests
    tests/unit/pf_BlockPlan_Tests.cpp
    pf_BlockPlan.cpp
  )
  target_compile_features(pf_BlockPlan_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_BlockPlan_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_definitions(pf_BlockPlan_Tests
    PRIVATE PF_BLOCKPLAN_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
  add_test(NAME pf_BlockPlan COMMAND pf_BlockPlan_Tests)
  set_tests_properties(pf_BlockPlan PROPERTIES LABELS "unit;fast;public")

endif()

#---------------------------------------------------------------------------
# THE SHARED DUMP WRITER.
#
# pf_StagingDump is the ONE writer of the staging dump format. The runtime
# writes it from pf_ZimplSeam::dumpRequest, where it holds a
# pf_ZimplCompileRequest, and pf_App --dry-run --dump-staging writes the same
# bytes from a plan. Two writers of one frozen format would drift, so the
# format lives here and dumpRequest is an adapter over it.
#
# THE TARGET SET IS DECIDED BY GREP, not by guess:
#
#   $ git grep -l "pf_StagingDump::" -- '*.cpp'
#         pf_ZimplSeam.cpp      -> compiled into the pf_zimpl_compiler LIBRARY
#         pf_Submit_Flow.cpp    -> compiled into pf_App
#
# so the writer goes to pf_zimpl_compiler (which reaches pf_RmpService,
# pf_SubService and the three Zimpl test/tool targets that link it) and to
# pf_App. The writer is DDS-free and compiler-free, so --dump-staging needs
# neither; pf_App's own link edge on pf_zimpl_compiler is the deep flag's
# (below).
#---------------------------------------------------------------------------
if(TARGET pf_zimpl_compiler)
  target_sources(pf_zimpl_compiler PRIVATE
    pf_StagingDump.cpp
  )
endif()
target_sources(pf_App PRIVATE
  pf_StagingDump.cpp
)

#---------------------------------------------------------------------------
# THE PLAN AND THE WALK.
#
# pf_StagingPlan holds the assembly RULES over a plain-std view and is
# DDS-FREE; pf_StagingPlan_Graph is the ONE WALK and is DDS-TAINTED, because
# pf_Graph.h and the three module headers all pull ace/Log_Msg.h into any
# translation unit that names them. That split is a measurement:
#
#   $ g++ -std=c++17 -fsyntax-only -I<repo> pf_StagingPlan.cpp     -> compiles
#   $ g++ -std=c++17 -fsyntax-only -I<repo> <TU naming pf_Graph.h> -> fatal:
#         pf_Rmp_Module.h:9: ace/Log_Msg.h: No such file or directory
#
# and it is what keeps pf_StagingPlan_Tests in the same light "unit;fast;public"
# class as pf_ZimplStaging_Tests and pf_BlockPlan_Tests.
#
# THE TARGET SET IS DECIDED BY GREP:
#
#   $ git grep -l "pf_StagingPlan::"       -- '*.cpp'
#   $ git grep -l "pf_StagingPlan_Graph::" -- '*.cpp'
#         pf_OpService_OverallProblem_Listener.cpp -> pf_OvrService
#         pf_Submit_Flow.cpp                       -> pf_App
#
# --dump-staging writes a request, it does not compile one, so these sources
# add no link edge on pf_zimpl_compiler; the deep flag's block below adds it.
#---------------------------------------------------------------------------
target_sources(pf_OvrService PRIVATE
  pf_StagingPlan.cpp
  pf_StagingPlan_Graph.cpp
)
target_sources(pf_App PRIVATE
  pf_StagingPlan.cpp
  pf_StagingPlan_Graph.cpp
)

if(PF_BUILD_UNIT_TESTS)
  #-------------------------------------------------------------------------
  # The plan's unit-test target.
  #
  # It links pf_StagingPlan.cpp and pf_ZimplStaging.cpp AND NOTHING ELSE.
  # Never the adapter: the adapter needs a pf_Graph, and a target that could
  # build one would need OPENDDS_TARGET_SOURCES, the generated Messenger types
  # and about eleven more translation units. The WALK is judged end to end
  # instead, by pf_StagingParity and pf_StagingRedump, and blocks.txt is what
  # makes its ORDER checkable at all.
  #-------------------------------------------------------------------------
  add_executable(pf_StagingPlan_Tests
    tests/unit/pf_StagingPlan_Tests.cpp
    pf_StagingPlan.cpp
    pf_ZimplStaging.cpp
  )
  target_compile_features(pf_StagingPlan_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_StagingPlan_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pf_StagingPlan COMMAND pf_StagingPlan_Tests)
  set_tests_properties(pf_StagingPlan PROPERTIES LABELS "unit;fast;public")
endif()

#---------------------------------------------------------------------------
# THE TWO PARITY TARGETS.
#
# Both compare against tests/fixtures/staging_parity/<case>/golden and NEITHER
# READS THE OTHER'S OUTPUT. That is the whole design: one runs the plan through
# the real binary, one runs the runtime under the dump, and the goldens --
# captured independently of this code -- are the anchor between them.
#
#   pf_StagingParity   pf_App --dry-run --dump-staging over each case's
#                      DOCUMENT. No constellation, no socket, no solver, so it
#                      is registered with the fast tool tests' labels.
#   pf_StagingRedump   the case's LANE under PF_ZIMPL_DUMP_DIR. It launches a
#                      full DDS constellation, so it takes the e2e lanes'
#                      labels, RUN_SERIAL and TIMEOUT 600.
#---------------------------------------------------------------------------
if(PF_BUILD_UNIT_TESTS)
  add_test(
    NAME pf_StagingParity
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/staging_parity.sh"
            --mode plan --pf-app "$<TARGET_FILE:pf_App>"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_StagingParity PROPERTIES
    LABELS "unit;fast;public"
    TIMEOUT 300)

  add_test(
    NAME pf_StagingRedump
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/staging_parity.sh"
            --mode redump
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_StagingRedump PROPERTIES
    LABELS "integration;distributed;public"
    RUN_SERIAL TRUE
    TIMEOUT 600)
endif()

#---------------------------------------------------------------------------
# THE DEEP FLAG.
#
# pf_App --dry-run --deep compiles every staged unit in-process, so pf_App
# LINKS the Zimpl compiler.
#
# CONSEQUENCE, STATED RATHER THAN DISCOVERED: the Zimpl-not-found branch of the
# block above is a FATAL_ERROR ("pf_RmpService and pf_SubService compile their
# models through it"), and pf_App is in that set too. A configure that
# cannot find Zimpl already fails; it would also have produced a pf_App
# that cannot link, which is exactly the wall that message exists to name.
#
# pf_DeepCheck itself is DDS-FREE -- it takes the PLAN, not the graph -- which
# is what lets the optional unit target below link it without OPENDDS_TARGET_
# SOURCES:
#
#   $ g++ -std=c++17 -fsyntax-only -I<repo> -I<repo>/pf_zimpl pf_DeepCheck.cpp
#     exit 0, no output
#
# The round trip, the adapter and the pointer map stay in pf_Submit_Flow.cpp,
# where --dump-staging already performs them and where the DDS types live.
#---------------------------------------------------------------------------
target_sources(pf_App PRIVATE
  pf_DeepCheck.cpp
)
target_include_directories(pf_App PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/pf_zimpl)
target_link_libraries(pf_App PRIVATE pf_zimpl_compiler)

#---------------------------------------------------------------------------
# THE ONE LINK EDGE THE CONFORMANCE RULES FORCE.
#
# ONE IMPLEMENTATION: the block-assignment rules CALL pf_BlockPlan::generate()
# -- the runtime's own routing -- and they do not re-implement routing.
# authoring_survey.md s4.2 is the argument: a second implementation of a
# neighbouring convention measured "Two implementations, three behaviours".
#
# pf_BlockPlan.cpp is compiled into pf_RmpService and pf_BlockPlan_Tests (the
# block above), and calling it from pf_DeepCheck needs it on the two
# targets that compile pf_DeepCheck.cpp. It carries NO new dependency: its only
# include beyond <set>/<string>/<unordered_map>/<vector> is pf_Globals.h, and
# pf_BlockPlan_Tests already proves the unit links with no DDS, no DIP and no
# Zimpl compiler.
#---------------------------------------------------------------------------
target_sources(pf_App PRIVATE
  pf_BlockPlan.cpp
)

#---------------------------------------------------------------------------
# THE MONOLITH ASSEMBLER.
#
# pf_App --dry-run --deep --monolith <out.zpl> assembles ONE Zimpl model
# equivalent to the decomposed problem, so a user can solve it with any solver
# and compare. The unit is DDS-FREE and solver-free -- it names pf_StagingPlan
# and pf_ProblemInput and nothing else:
#
#   $ g++ -std=c++17 -fsyntax-only -I<repo> pf_MonolithAssembler.cpp
#     exit 0, no output
#
# so it is compiled into pf_App (which reaches it through pf_DeepCheck) and
# into the light unit target below, and into NOTHING ELSE. No service, no
# solver manager and no listener links it: it is a CHECK, not a repair.
#---------------------------------------------------------------------------
target_sources(pf_App PRIVATE
  pf_MonolithAssembler.cpp
)

if(PF_BUILD_UNIT_TESTS)
  #-------------------------------------------------------------------------
  # The CLASSIFIER's unit target.
  #
  # It links pf_DeepCheck.cpp and the compiler library and NOTHING ELSE. The
  # classifier is a free DDS-free function -- pf_DeepCheck::classify() -- and
  # the four rules it applies were read off three REAL diagnostics captured
  # through the facade. This target is what keeps them
  # honest when a vendor bump reworks Zimpl's wording.
  #-------------------------------------------------------------------------
  # pf_BlockPlan.cpp is linked for the reason the block above gives: the
  # conformance rules CALL the runtime's routing rather than restating it.
  # pf_MonolithAssembler.cpp for the same reason: pf_DeepCheck.cpp calls the
  # assembler under --monolith, so every target that compiles the reviewer
  # needs the unit it calls. It carries NO new dependency.
  # pf_ResourceDrive.cpp for the same "one implementation" reason: the
  # base-symbol reduction the coupling manifest applies is spelled in
  # pf_ResourceDrive, beside the upward-interface rule that applies it too.
  add_executable(pf_DeepCheck_Tests
    tests/unit/pf_DeepCheck_Tests.cpp
    pf_DeepCheck.cpp
    pf_BlockPlan.cpp
    pf_MonolithAssembler.cpp
    pf_ZimplStaging.cpp
    pf_ResourceDrive.cpp
  )
  target_compile_features(pf_DeepCheck_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_DeepCheck_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/pf_zimpl)
  target_link_libraries(pf_DeepCheck_Tests PRIVATE pf_zimpl_compiler)
  add_test(NAME pf_DeepCheck COMMAND pf_DeepCheck_Tests)
  set_tests_properties(pf_DeepCheck PROPERTIES LABELS "unit;fast;public")
  # Z52's floor over a child's column bounds summed exactly: 1e16, -1 and -1e16 keep their -1
  add_test(NAME pf_DeepGateFloorKeepsTheSmallTerm COMMAND pf_DeepCheck_Tests cancelling_floor)
  set_tests_properties(pf_DeepGateFloorKeepsTheSmallTerm PROPERTIES LABELS "unit;fast;public")

  # Rules of the deep review, each a named test: the coupling manifest's owner
  # of a master row and its keys of a symbol; the theta floor of a ranged row.
  # The source closure of pf_DeepCheck_Tests.
  add_executable(pf_DeepRules_Tests
    tests/unit/pf_DeepRules_Tests.cpp
    pf_DeepCheck.cpp
    pf_BlockPlan.cpp
    pf_MonolithAssembler.cpp
    pf_ZimplStaging.cpp
    pf_ResourceDrive.cpp
  )
  target_compile_features(pf_DeepRules_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_DeepRules_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/pf_zimpl)
  target_link_libraries(pf_DeepRules_Tests PRIVATE pf_zimpl_compiler)
  foreach(pf_deep_rule
      "pf_ManifestGivesMasterRowsToTheMaster:master_rows"
      "pf_ManifestKeepsEveryKeyOfASymbol:every_key"
      "pf_ThetaFloorReadsARangedRow:ranged_floor")
    string(REPLACE ":" ";" pf_deep_pair "${pf_deep_rule}")
    list(GET pf_deep_pair 0 pf_deep_name)
    list(GET pf_deep_pair 1 pf_deep_case)
    add_test(NAME ${pf_deep_name} COMMAND pf_DeepRules_Tests ${pf_deep_case})
    set_tests_properties(${pf_deep_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  # Rules of the Zimpl compiler and its cache, each a named test: an input is
  # never named like the compiler's own capture; an invalidation reaches a
  # compile in flight.
  add_executable(pf_CompilerRules_Tests tests/unit/pf_CompilerRules_Tests.cpp)
  target_compile_features(pf_CompilerRules_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_CompilerRules_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_CompilerRules_Tests PRIVATE pf_zimpl_compiler Threads::Threads)
  foreach(pf_compiler_rule
      "pf_ZimplCliCaptureNeverNamesAnInput:capture_names"
      "pf_CacheInvalidationReachesInFlight:cache_in_flight")
    string(REPLACE ":" ";" pf_compiler_pair "${pf_compiler_rule}")
    list(GET pf_compiler_pair 0 pf_compiler_name)
    list(GET pf_compiler_pair 1 pf_compiler_case)
    add_test(NAME ${pf_compiler_name} COMMAND pf_CompilerRules_Tests ${pf_compiler_case})
    set_tests_properties(${pf_compiler_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  # THE ENGINES REFUSAL INVENTORY, REVIEWER-LINKED. Entry E3 (an
  # LP-only engine at a price leaf over an INTEGRAL compiled block model) is a
  # --deep refusal, so it needs the reviewer and the compiler this target list
  # already names. The SAME source file as pf_RefusalInventory_Engines_Tests,
  # compiled with PF_INVENTORY_REVIEWER, so the entry lives in the inventory
  # that owns engine refusals; the codec-only target compiles it without the reviewer.
  add_executable(pf_RefusalInventory_Engines_Reviewer_Tests
    tests/unit/pf_RefusalInventory_Engines_Tests.cpp
    pf_DeepCheck.cpp
    pf_BlockPlan.cpp
    pf_MonolithAssembler.cpp
    pf_ResourceDrive.cpp
    pf_StagingPlan.cpp
    pf_ZimplStaging.cpp
  )
  target_compile_features(pf_RefusalInventory_Engines_Reviewer_Tests PRIVATE cxx_std_17)
  target_compile_definitions(pf_RefusalInventory_Engines_Reviewer_Tests
    PRIVATE PF_INVENTORY_REVIEWER=1)
  target_include_directories(pf_RefusalInventory_Engines_Reviewer_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/pf_zimpl)
  target_link_libraries(pf_RefusalInventory_Engines_Reviewer_Tests
    PRIVATE pf_zimpl_compiler pf_problem_input)
  add_test(NAME pf_RefusalInventory_Engines_Reviewer
           COMMAND pf_RefusalInventory_Engines_Reviewer_Tests)
  set_tests_properties(pf_RefusalInventory_Engines_Reviewer
                       PROPERTIES LABELS "unit;fast;public")

  #-------------------------------------------------------------------------
  # THE ASSEMBLY RULES, one at a time.
  #
  # tests/tools/monolith_oracle.sh is the end-to-end pin and it is the harder
  # evidence; what it cannot do is say WHICH rule broke when a number is wrong.
  # This target judges each rule over units built by hand: it constructs no
  # plan, compiles nothing, opens no file and needs no solver, so it stays in
  # the unit;fast;public class beside the classifier's own target.
  #
  # It links pf_problem_input because the assembler names pf_ProblemDefinition
  # and pf_Json's pointer escaper, which is the same library pf_DeepCheck_Tests
  # already resolves those symbols from.
  #-------------------------------------------------------------------------
  add_executable(pf_MonolithAssembler_Tests
    tests/unit/pf_MonolithAssembler_Tests.cpp
    pf_MonolithAssembler.cpp
    pf_StagingPlan.cpp
    pf_ZimplStaging.cpp
  )
  target_compile_features(pf_MonolithAssembler_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_MonolithAssembler_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_MonolithAssembler_Tests PRIVATE pf_problem_input)
  add_test(NAME pf_MonolithAssembler COMMAND pf_MonolithAssembler_Tests)
  set_tests_properties(pf_MonolithAssembler PROPERTIES LABELS "unit;fast;public")
  # The model preserved: the domain reader returns the authored expression; the gathered model and the monolith fuse a
  # column with another only where ownership says they are one variable; an include's tail is kept.
  add_test(NAME pf_MonolithKeepsAuthoredBounds
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_MonolithKeepsAuthoredBounds_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  add_test(NAME pf_GatherRefusesAnUnownedNameMatch
    COMMAND "${CMAKE_COMMAND}" -E env "CXX=${CMAKE_CXX_COMPILER}"
            python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_GatherRefusesAnUnownedNameMatch_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME pf_MonolithKeepsAPrivateAncestorApart
    COMMAND "${CMAKE_COMMAND}" -E env "CXX=${CMAKE_CXX_COMPILER}"
            python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_MonolithCaseRunner.py" "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_MonolithPrivateAncestor_Tests.cpp")
  add_test(NAME pf_MonolithKeepsAnIncludesTail
    COMMAND "${CMAKE_COMMAND}" -E env "CXX=${CMAKE_CXX_COMPILER}"
            python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_MonolithCaseRunner.py" "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_MonolithIncludeTail_Tests.cpp")
  add_test(NAME pf_MonolithRefusesAGeneratedNameCollision
    COMMAND "${CMAKE_COMMAND}" -E env "CXX=${CMAKE_CXX_COMPILER}"
            python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_MonolithCaseRunner.py" "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_MonolithIdentifierCollision_Tests.cpp")
  set_tests_properties(pf_MonolithKeepsAuthoredBounds pf_GatherRefusesAnUnownedNameMatch pf_MonolithKeepsAPrivateAncestorApart
                       pf_MonolithKeepsAnIncludesTail pf_MonolithRefusesAGeneratedNameCollision
                       PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)
  add_test(NAME pf_StagingRefusesAnAliasedTemplate
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_StagingRefusesAnAliasedTemplate_Tests.py"
            --app "$<TARGET_FILE:pf_App>")
  set_tests_properties(pf_StagingRefusesAnAliasedTemplate PROPERTIES LABELS "unit;fast;public" TIMEOUT 600)
  add_test(NAME pf_CouplingManifestsMatchTheirSchema
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_CouplingManifestsMatchTheirSchema_Tests.py"
            "$<TARGET_FILE:pf_App>" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_CouplingManifestsMatchTheirSchema PROPERTIES LABELS "unit;fast;public" TIMEOUT 600)
  # THE MODEL PRESERVED: an independent original (tests/fixtures/p02_model_preserved) written as a price document,
  # assembled by pf_App --monolith, compiled by Zimpl and evaluated at eight assignments -- as authored, with its
  # leaves reversed and with its objective's constant raised by 7.
  add_test(NAME pf_ModelPreservedAtEveryAssignment
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_ModelPreservedAtEveryAssignment_Tests.py"
            --app "$<TARGET_FILE:pf_App>")
  set_tests_properties(pf_ModelPreservedAtEveryAssignment PROPERTIES LABELS "unit;fast;public" TIMEOUT 300
                       SKIP_RETURN_CODE 77)
  # Rules of the monolith's equivalence, each a named test on assemble().
  foreach(pf_monolith_rule
          "pf_MonolithKeepsTheEpigraphsCeiling=epigraph_ceiling"
          "pf_MonolithRefusesADroppedTighterDomain=tighter_domain"
          "pf_MonolithKeepsSiblingCouplingColumnsApart=sibling_coupling")
    string(REPLACE "=" ";" pf_monolith_rule_pair "${pf_monolith_rule}")
    list(GET pf_monolith_rule_pair 0 pf_monolith_rule_name)
    list(GET pf_monolith_rule_pair 1 pf_monolith_rule_case)
    add_test(NAME ${pf_monolith_rule_name} COMMAND pf_MonolithAssembler_Tests ${pf_monolith_rule_case})
    set_tests_properties(${pf_monolith_rule_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  #-------------------------------------------------------------------------
  # THE AGREEMENT PROTOCOL, over every recorded oracle in the tree.
  #
  # It runs the REAL pf_App with --dry-run --deep --monolith on each document
  # that has a recorded oracle, compiles the assembled model with the tree's
  # Zimpl and solves it with a CLI solver. NO CONSTELLATION and NO DDS, so it
  # is unit;fast;public rather than e2e-class -- the independence it needs is
  # from the SOLVER MANAGERS, and a CLI solver gives it that without a lane.
  #
  # IT SKIPS, WITH A PRINTED REASON, when the machine has no Zimpl binary or no
  # CLI solver, and exits 0 when it does. A missing vendor binary is not a
  # statement about this tree's arithmetic, and a target that went red for one
  # would teach whoever reads it to ignore it.
  #-------------------------------------------------------------------------
  #
  # THE ROW THAT BINDS cuOpt is a test of its own, label `cuopt`: on a machine
  # whose runtime cannot execute that engine pf_App refuses the document before
  # it assembles anything, and the row is Skipped (exit 77), never Failed --
  # as the cuOpt lanes are on a host without a GPU.
  add_test(
    NAME pf_MonolithOracle
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/monolith_oracle.sh"
            --pf-app "$<TARGET_FILE:pf_App>" --except pfe004h_fallback
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_MonolithOracle PROPERTIES
    LABELS "unit;fast;public"
    SKIP_RETURN_CODE 77
    TIMEOUT 900)
  add_test(
    NAME pf_MonolithOracleCuopt
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/monolith_oracle.sh"
            --pf-app "$<TARGET_FILE:pf_App>" --case pfe004h_fallback
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_MonolithOracleCuopt PROPERTIES
    LABELS "unit;fast;public;cuopt"
    SKIP_RETURN_CODE 77
    TIMEOUT 300)

  #-------------------------------------------------------------------------
  # THE PIN. deep_inventory.sh runs the REAL pf_App on each adversarial
  # case and asserts each EXPECTED code AND pointer, and for the control case
  # asserts that the deep code is ABSENT -- because the codec refused first and
  # --deep is never entered. That absence is the order-of-authority claim, and
  # it is the only way to check it from outside.
  #-------------------------------------------------------------------------
  add_test(
    NAME pf_DeepInventory
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/deep_inventory.sh"
            --pf-app "$<TARGET_FILE:pf_App>"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_DeepInventory PROPERTIES
    LABELS "unit;fast;public"
    TIMEOUT 300)

  #-------------------------------------------------------------------------
  # THROUGH THE CLI. `pf spec validate --deep` through the real CLI
  # and the real conductor. It creates no DDS participant -- spec.validate runs
  # pf_App --dry-run as a child -- but it does start a conductor daemon, so it
  # takes the e2e class's labels and RUN_SERIAL.
  #-------------------------------------------------------------------------
  add_test(
    NAME pf_SpecValidateDeep
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_spec_validate_deep.sh"
            --pf        "$<TARGET_FILE:pf>"
            --conductor "$<TARGET_FILE:pf_Conductor>"
            --pf-app    "$<TARGET_FILE:pf_App>"
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_SpecValidateDeep PROPERTIES
    LABELS "integration;distributed;public"
    RUN_SERIAL TRUE
    TIMEOUT 600)
endif()

#---------------------------------------------------------------------------
# THE DOCUMENT LANE's smoke.
#
# tests/e2e/run_document.sh runs ANY deep-valid definition end to end from a
# document path and a source root. Registered here on pfi001 -- the all-inline
# fixture, whose hand oracle is 8.0 -- so the instrument itself is
# guarded rather than only used.
#
# ONE case and not the corpus, deliberately. The lane's value is that it takes an
# argument, and a ctest target that ran ten documents would be a corpus runner
# with a lane inside it; the goldens are RECORDED in
# docs/design/reviewer_conformance.md, where a disagreement with a hand oracle is
# a question for a reviewer rather than a red build for everyone.
#
# It starts a private constellation, so it takes the e2e class's labels and
# RUN_SERIAL, exactly as pf_SpecValidateDeep does. It runs on domain 260 / port
# 12360 -- the engine lanes' wire -- so it takes their RESOURCE_LOCK too.
#
# NOT ADDED TO tests/tools/lanes.txt: the document lane is a tool, not a matrix
# anchor, and a lane whose argument is a document has no one normalized output to
# be byte-stable against.
#---------------------------------------------------------------------------
if(PF_BUILD_UNIT_TESTS)
  add_test(
    NAME pf_DocumentLane
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem     "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/pfi001/Pfi_001.problem.json"
            --source-root "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/pfi001"
            --expect 8.0
            --domain 260 --inforepo-port 12360
            --expect-bound 8.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_DocumentLane PROPERTIES
    LABELS "integration;distributed;public"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 600)
endif()

#---------------------------------------------------------------------------
# THE BOUND OF A ROUND PRICED AT THE ORACLE'S DUALS
# (tests/fixtures/scaled_coupling: minimize 10 z subject to 2e8 x + z = 1;
# the optimum is 0). The master is seeded with the leaf's origin and stands
# at 10, and the round priced at the oracle's duals admits nothing. Two
# lanes, each with the test hook PF_TEST_FAULT_PRICE on the leaf
# (pf_TestFault.h):
#
#   pf_e2e_override_round_bound   the leaf answers `inner_truncated` with its
#       bound beside it. The bound that round files is L(u*) = 0 -- never the
#       master's own objective, which is a bound only at the master's own
#       duals -- and the answer is feasible 10 over bestBound 0.
#   pf_e2e_override_round_blank   the leaf's answer carries no proof word. It
#       is not an exact price: the bound at u* is not formed, and the answer
#       is feasible with no bound published.
#
# run_document.sh's wire, so dds_lane_260.
#---------------------------------------------------------------------------
if(PF_BUILD_UNIT_TESTS)
  add_test(
    NAME pf_e2e_override_round_bound
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem     "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/scaled_coupling/scaled_coupling.problem.json"
            --source-root "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/scaled_coupling"
            --expect-status feasible --expect-incumbent 10 --expect-app-exit 10
            --expect-line "sub1=PF_TEST_FAULT event=price_truncate fault=truncate@10048 service=10048 bound=0"
            --expect-line "rmp=PF_ORACLE_STEP event=dual_step .* exact_blocks=0 .* formed=1 .* l_ustar=0 .* node_lb_after=0 "
            --expect-line "rmp=Published OVERALL_RESULTS .*: status=feasible. objective=10. bestBound=0. "
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_override_round_bound PROPERTIES
    ENVIRONMENT "PF_TEST_FAULT_PRICE=truncate@10048")
  add_test(
    NAME pf_e2e_override_round_blank
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem     "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/scaled_coupling/scaled_coupling.problem.json"
            --source-root "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/scaled_coupling"
            --expect-status feasible --expect-incumbent 10 --expect-app-exit 10
            --expect-line "sub1=PF_TEST_FAULT event=price_blank fault=blank@10048 service=10048"
            --expect-line "rmp=PF_ORACLE_STEP event=dual_step .* exact_blocks=0 .* formed=0 why=block_0_inexact_without_bound"
            --expect-line "rmp=BestLB += +none"
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_override_round_blank PROPERTIES
    ENVIRONMENT "PF_TEST_FAULT_PRICE=blank@10048")
  set_tests_properties(pf_e2e_override_round_bound pf_e2e_override_round_blank PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 600)
endif()

#---------------------------------------------------------------------------
# THE ADDRESS OPTIONS' LANE.
#
# run_document.sh, run_scenario.sh and run_engines.sh take --inforepo-host H
# (the address the InfoRepo listens on and every process is given) and
# --advertise A (the address every process advertises, by the transport file
# lib.sh's pf_lib_address_args writes: -DCPSConfigFile and -ORBListenEndpoints
# iiop://A:, the form a run across two hosts uses). Neither
# given, every launch line is the default one, and every other lane runs
# that path. This lane runs the other one, pfi001 with both at 127.0.0.1, on
# one host: the answer (optimal 8.0 against the hand oracle, the application's
# exit 0), the Register's acknowledgements naming tcp://127.0.0.1:, and the
# application's pre-publish match reading builtin_data=1 -- the built-in topics
# live, which -DCPSDefaultAddress loses. Asserted through
# run_document.sh's expected-status mode, the mode that carries --expect-line.
#
# Its own wire, domain 261 / port 12361, which no other registration and no
# runner default uses, and its own RESOURCE_LOCK. The e2e class's labels and
# RUN_SERIAL, as pf_DocumentLane. NOT ADDED TO tests/tools/lanes.txt, for
# pf_DocumentLane's reason.
#---------------------------------------------------------------------------
if(PF_BUILD_UNIT_TESTS)
  add_test(
    NAME pf_e2e_address_options
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_document.sh"
            --problem     "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/pfi001/Pfi_001.problem.json"
            --source-root "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/pfi001"
            --expect 8.0
            --expect-status optimal --expect-app-exit 0
            --expect-line "reg=PF_REGISTRY_ACK code=registry[.]service_registered .*endpoint=tcp://127[.]0[.]0[.]1:"
            --expect-line "app=builtin_data=1[^0-9]"
            --inforepo-host 127.0.0.1 --advertise 127.0.0.1
            --domain 261 --inforepo-port 12361
            --expect-bound 8.0
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_address_options PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_261
    TIMEOUT 600)

  #-------------------------------------------------------------------------
  # THE LIKE-FOR-LIKE ROWS (tests/e2e/lfl/run_lfl.sh; tests/e2e/README.md).
  #
  # Six measured rows whose answer AND path are known to the digit, each run
  # again under the settings of its recorded run and held to its values: the objective, the
  # proof word, the root's rounds, the children's confirmations. A case names
  # its instance (a row of tests/fixtures/lfl/MANIFEST.tsv: the f3 and f4 rows are
  # regenerated and refused on a digest miss, the f5 row is kept as files and
  # refused the same way), the switches it runs under
  # (tests/e2e/lfl/env) and its expectations (tests/e2e/lfl/cases).
  #
  #   k4_wide_root_cpu  256 devices, four feeders, the fused LP on the CPU
  #                     engine: one round, 310.88128624947217
  #   x_lp_clean        the fault matrix's clean LP cell: one round,
  #                     2573.7879925660686
  #   x_int_clean       its clean integer cell: certified_mip at round 0
  #   mipa_s3           the integer like-for-like row: certified_mip,
  #                     117645.99999999987, no root round, 4 of 4 plans
  #   twelve            four integer instances under three block orders:
  #                     twelve of twelve certified at round 0
  #   two_host_k4       the K = 4 row with services on a second host: one
  #                     round, the same objective. NEEDS A HOST MAP
  #                     (PF_E2E_LFL_HOST_MAP, and PF_E2E_HOST_MAP beside it);
  #                     without one it prints one SKIP line and exits 77.
  #
  # Minutes each (the K = 4 rows stand up 82 services; the twelve is twelve
  # runs), so they are lanes, not part of the fast suite, and NOT ADDED TO
  # tests/tools/lanes.txt (the matrix is the CPU correctness matrix; these
  # hold measured values). Their own wire, domain 262 / port 12362, under
  # dds_lane_262: the two K = 4 rows and x_lp_clean run under RTPS discovery
  # (no port is named to the harness: the key's default), the integer rows
  # under the repository, as each is recorded.
  #-------------------------------------------------------------------------
  #   stale_candidate   a mid's model moves between the seed and the candidate
  #                     (test hooks): nothing formed over the old model is
  #                     filed as a bound; the optimum of the model it holds
  #                     then, by pricing.
  #   trust_unformed    mipa_s3 with one mid's price at u* carrying no proof
  #                     word (a test hook): the certificate is issued without
  #                     the complete trust-price round, and the answer is
  #                     proven_under_contract, contract shipped_models.
  #   trust_unformed_below  mipa_s3 with one LEAF's price below a mid
  #                     carrying no proof word (a test hook): that mid's own
  #                     certificate lacks the complete trust-price round, it
  #                     answers its parent proven_under_contract, and the
  #                     root's answer stands under the same contract.
  #   stale_after_round a mid's model moves in the middle of the root's
  #                     pricing rounds (test hooks), after a bound is filed
  #                     over the model it held: every bound filed so far is
  #                     withheld, and the root earns the moved model's
  #                     optimum and its bound again by pricing.
  #   engine_limit_clp  the LP cell with pf.oracle.engine_s at a nanosecond:
  #                     the limit ends every engine solve of the oracle, the
  #                     confirmation's among them; the seed's record says so,
  #                     the unsolved confirmation is declined as
  #                     model_not_solved with the limit, and the campaign
  #                     answers feasible/unproven, the proof withheld.
  #   engine_limit_clp_ample  its twin at 10 s: the limit does not fire, and
  #                     the cell proves its optimum as with no limit named.
  #   window_interval   the LP cell cut by its round budget, one mid's proved
  #                     prices answered as intervals (a test hook): the
  #                     window's probe vouches for nothing, the bound keeps
  #                     valid_if=shipped_models and the note names the probe.
  #   window_copies     the LP cell cut by its round budget, its bound from the
  #                     document's declared copies: the envelope carries
  #                     valid_if=copies_are_relaxations beside the bound.
  #   x_lp_seed_tiny    the LP cell with the root's seed of a confirmed plan
  #                     moved one coordinate 4.5e-8 cheaper after the
  #                     confirmation (a test hook): inside the band in which
  #                     the mid judges its stored point in the sent point's
  #                     place (1e-9 of each coordinate's magnitude), so the
  #                     answer stands, optimal/proven at the moved point's
  #                     value, 4.5e-8 below the optimum.
  #   x_lp_seed_1e6     the same move at 1e-6, past that band: the mid
  #                     declines the candidate, the root refuses it, and the
  #                     campaign ends unknown with its bound carried.
  #   x_lp_leaf_figure  the LP cell with one leaf's engine reporting each
  #                     solved round's objective 1 above its point's value (a
  #                     test hook): the leaf publishes its point's value under
  #                     the round's costs, and the answer is the clean cell's.
  # x_lp_clean, x_lp_leaf_stale, x_lp_seed_tiny, x_lp_seed_1e6 and x_lp_leaf_figure then send a SECOND REVISION
  # (tests/e2e/lfl/updates/x_lp_demand.update.json: the root's demand from 321 to 330, one data file): the root resumes
  # its fused LP from the basis it kept (pf_RootStart.h, PF_ORACLE_START start=warm), and the second answer is held to
  # the values a cold start gives, to the digit.
  # x_lp_same and x_int_same send the first document again, whole, from the application that sent it, and
  # x_lp_revised_again sends the second revision whole and then again from one more client: the root's fused LP and
  # its costs are, bit for bit, the ones its kept answer answers, no engine runs (PF_ORACLE_START start=kept
  # why=unchanged engine=none; at the integer cell the fused MIP's kept result stands too), and the answer is the one
  # before it, to the digit. In x_lp_leaf_stale the mid asks its leaves to confirm their slices together.
  # x_lp_mid_revised sends another second revision, which moves one side of the MID 1048's model
  # (tests/e2e/lfl/updates/x_lp_mid_capacity.update.json: its base capacity of one resource, one data file): the mid
  # patches the model it compiled and ships it under the stamp of the revision it then holds (2000001 where its first
  # ship carried 1000001), and the answer is the one x_lp_mid_revised_compiled gives under the command-line compiler,
  # which compiles every revision, to the digit. x_lp_mid_revised_stale moves the mid's own model right after that
  # ship (test hooks): the stamp moves as after a compiled revision (2000002), the mid declines the root's
  # confirmation over 2000001 as stale, and the root takes its seeds back, gathers again and answers over the models
  # its children hold then -- the records and the answer of x_lp_mid_revised_stale_compiled, to the digit.
  foreach(pf_lfl_case k4_wide_root_cpu x_lp_clean x_int_clean mipa_s3 two_host_k4 stale_candidate trust_unformed
                      trust_unformed_below stale_after_round x_lp_leaf_stale
                      engine_limit_clp engine_limit_clp_ample window_interval window_copies x_lp_seed_tiny
                      x_lp_seed_1e6 x_lp_leaf_figure x_lp_same x_lp_revised_again x_int_same
                      x_lp_mid_revised x_lp_mid_revised_compiled x_lp_mid_revised_stale
                      x_lp_mid_revised_stale_compiled)
    add_test(
      NAME pf_e2e_lfl_${pf_lfl_case}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/lfl/run_lfl.sh"
              --case ${pf_lfl_case} --domain 262 --inforepo-port 12362
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(pf_e2e_lfl_${pf_lfl_case} PROPERTIES
      LABELS "integration;distributed;public;e2e;lane;lfl"
      RUN_SERIAL TRUE
      RESOURCE_LOCK dds_lane_262
      TIMEOUT 2700)
  endforeach()
  set_tests_properties(pf_e2e_lfl_two_host_k4 PROPERTIES SKIP_RETURN_CODE 77)
  # cuOpt at the root (`needs cuopt`): the LP cell's fused LP on the GPU engine, its point admitted under an
  # application contract of 1e-4 (proven_under_contract), and refused under the strict check with the exact engine
  # answering (proven); each sends the second revision, PDLP started from the first answer's point. In
  # x_lp_gpu_root_warm_refused a test hook moves that warm answer before the check (PF_TEST_FAULT_WARM): the check
  # refuses it and the GPU solves the revision again without the point, its answer admitted under the same contract.
  # x_lp_gpu_root_revised_again sends the second revision again from one more client: no engine runs, the kept point is
  # checked at the new revision and admitted under the same contract, and the answer is the second one, to the digit.
  # f5_gpu_root_incumbent_closes runs the f5 row of 1,024 devices with the engine and the contract at 1e-9: at its
  # second revision (prices x 0.95) the master's value lies further below the incumbent DIP filed than the close's
  # tolerance and the incumbent's own value lies within it of the valid bound, and round zero closes on the incumbent
  # and the bound (seeds_close=incumbent); the same revision sent again from one more client closes the same way.
  # Skipped where cuOpt cannot run.
  # The cuOpt lanes' probe skips a case only where the product's dry run names why cuOpt cannot run here, and
  # fails it on any other failure of the dry run (no pf_App, one that cannot start): the lanes stubbed out, no wire.
  add_test(NAME pf_LflCuoptProbeSkipsOnlyWhereCuoptCannotRun
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/lfl/selftest_cuopt_probe.sh" "$<TARGET_FILE:pf_App>")
  set_tests_properties(pf_LflCuoptProbeSkipsOnlyWhereCuoptCannotRun PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
  foreach(pf_lfl_case x_lp_gpu_root_contract x_lp_gpu_root_strict x_lp_gpu_root_warm_refused x_lp_gpu_root_revised_again
                      f5_gpu_root_incumbent_closes)
    add_test(
      NAME pf_e2e_lfl_${pf_lfl_case}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/lfl/run_lfl.sh"
              --case ${pf_lfl_case} --domain 262 --inforepo-port 12362
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(pf_e2e_lfl_${pf_lfl_case} PROPERTIES
      LABELS "integration;distributed;public;e2e;lane;lfl;cuopt"
      RUN_SERIAL TRUE
      RESOURCE_LOCK dds_lane_262
      TIMEOUT 2700
      SKIP_RETURN_CODE 77)
  endforeach()
  # cuOpt at the INTEGER root (`needs cuopt`, pf.oracle.engine_gpu_mip): the root's fused MIP handed to cuOpt on the
  # integer rows -- x_int_clean_gpu_mip on the s3 row (the clean integer cell's, mipa_s3's and the twelve's s3),
  # twelve_s1_gpu_mip and twelve_s2_gpu_mip on the twelve's other depth-3 rows, twelve_d4_gpu_mip on the depth-4 row,
  # f3_w8_int_gpu_mip and f3_w16_int_gpu_mip on the two-level integer rows (sites choosing plans under the root, the
  # larger one's fused MIP 3,233 rows by 3,456 columns). The engine's point is checked by the product and admitted as
  # the root's incumbent with no proof and no bound: no round-zero certificate is issued on it, and the root prices on
  # to the word the pricing gives, its value within the stop tolerance of CBC's on the same row and its bound at or
  # below that value.
  # x_int_clean_gpu_mip_refused hands the s3 row's fused MIP to cuOpt's primal heuristics alone (cuopt_heuristics)
  # under the strict contract: their point leaves a row beyond the row tolerance, the check refuses it, and CBC answers
  # the same model -- the CBC row's own answer, certified_mip at round zero, with mip_engine_fallback=cbc on the
  # envelope. Skipped where cuOpt cannot run.
  foreach(pf_lfl_case x_int_clean_gpu_mip x_int_clean_gpu_mip_refused twelve_s1_gpu_mip twelve_s2_gpu_mip twelve_d4_gpu_mip
                      f3_w8_int_gpu_mip f3_w16_int_gpu_mip)
    add_test(
      NAME pf_e2e_lfl_${pf_lfl_case}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/lfl/run_lfl.sh"
              --case ${pf_lfl_case} --domain 262 --inforepo-port 12362
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(pf_e2e_lfl_${pf_lfl_case} PROPERTIES
      LABELS "integration;distributed;public;e2e;lane;lfl;cuopt"
      RUN_SERIAL TRUE
      RESOURCE_LOCK dds_lane_262
      TIMEOUT 2700
      SKIP_RETURN_CODE 77)
  endforeach()
  add_test(
    NAME pf_e2e_lfl_twelve
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/lfl/run_lfl.sh"
            --suite twelve --domain 262 --inforepo-port 12362
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_lfl_twelve PROPERTIES
    LABELS "integration;distributed;public;e2e;lane;lfl"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_262
    TIMEOUT 7200)

  #-------------------------------------------------------------------------
  # THE FAULT MATRIX (tests/e2e/lfl/suites/matrix.txt): 47 rows, clean cells
  # and cells in which ONE named service is made to misbehave by a test hook
  # (PF_TEST_FAULT_*, pf_TestFault.h: a mid that ships a relaxed, a tightened
  # or a stale model, a child that corrupts a plan or lies in a confirmation,
  # a parent that seeds what is not checked), on an LP tree and an integer
  # tree, at two depths. It runs against the product's own executables: the
  # hooks are compiled in and inert unless a row sets one. Each row is held
  # to the status, the proof word, the objective, the bound and the rounds
  # recorded for it: 36 correct, 2 correct and unproven, 9
  # honest ends with a valid bound; no row wrong, no bound invalid.
  #
  # A LONG lane (about twenty minutes), label `matrix`: `ctest -L matrix`.
  # Its own wire, domain 263 / port 12363, under dds_lane_263.
  #-------------------------------------------------------------------------
  add_test(
    NAME pf_e2e_matrix
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/lfl/run_lfl.sh"
            --suite matrix --domain 263 --inforepo-port 12363
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_matrix PROPERTIES
    LABELS "integration;distributed;public;e2e;lane;matrix"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_263
    TIMEOUT 7200)
endif()

#---------------------------------------------------------------------------
# THE LAUNCH PROVIDER'S LANE, the remote path's
# single-host twin: `pf deploy start` through a profile that places every
# process on this host under pf_Launch (tests/e2e/run_workbench.sh --scenario
# wb-launch, assert_wb_launch.sh). Ungated: every host's suite proves the
# wrapper path. The lanes' wire, 260 / 12360, under their lock; W9 in
# tests/tools/lanes.txt.
#---------------------------------------------------------------------------
if(PF_BUILD_UNIT_TESTS)
  add_test(
    NAME pf_e2e_wb_launch
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_workbench.sh"
            --scenario wb-launch --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_wb_launch PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 600)

  # The workbench's basic scenario, the runner's default: the front end over
  # the nested constellation the harness stages, with a stop and a spec
  # validation among its steps (assert_wb_basic.sh).
  add_test(
    NAME pf_e2e_wb_basic
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_workbench.sh"
            --scenario wb-basic --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_wb_basic PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 600)

  # THE DOCUMENT-NAMED CHILDREN'S LANE: the committed four-child performance
  # exemplar deployed through a profile whose subproblem placement says spawn,
  # each child spawned through pf_Launch under its document id over the
  # control plane and root master the harness stands up (run_workbench.sh
  # --scenario wb-named, assert_wb_named.sh). Ungated, on the lanes' wire and
  # lock; W27 in tests/tools/lanes.txt.
  add_test(
    NAME pf_e2e_wb_named
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_workbench.sh"
            --scenario wb-named --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_e2e_wb_named PROPERTIES
    LABELS "integration;distributed;public;e2e;lane"
    RUN_SERIAL TRUE
    RESOURCE_LOCK dds_lane_260
    TIMEOUT 600)

  # THE REMOTE LANES
  # RL-1 to RL-7, label `remote`: the wb002 spawn deployment with one or three
  # leaves on another host over ssh (run_workbench.sh --scenario wb-remote-N,
  # assert_wb_remote.sh; deployment_supervisor.md s11). GATED: the runner takes
  # its base profile from PF_REMOTE_PROFILE and, when that names no readable
  # file, prints one SKIP line and exits 77, which SKIP_RETURN_CODE makes ctest
  # report as Skipped -- the cuOpt lanes' pattern. `ctest -LE remote` leaves
  # them out; W10 to W16 in tests/tools/lanes.txt.
  set(PF_E2E_REMOTE_LANES 1 2 3 4 5 6 7)
  foreach(pf_rl IN LISTS PF_E2E_REMOTE_LANES)
    add_test(
      NAME pf_e2e_wb_remote_${pf_rl}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_workbench.sh"
              --scenario wb-remote-${pf_rl} --domain 260 --inforepo-port 12360
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(pf_e2e_wb_remote_${pf_rl} PROPERTIES
      LABELS "integration;distributed;public;e2e;lane;remote"
      RUN_SERIAL TRUE
      RESOURCE_LOCK dds_lane_260
      TIMEOUT 600
      SKIP_RETURN_CODE 77)
  endforeach()

  # THE FAULT LANES RF-1 to RF-10 on the wb002
  # LIMITS document (run_workbench.sh --scenario wb-fail-N, assert_wb_fail.sh):
  # one fault each on a live deployment. Eight need the remote host and take the
  # RL lanes' gate (label `remote`, Skipped 77 without PF_REMOTE_PROFILE); RF-8
  # (the InfoRepo killed) and RF-9 (a leaf excluded by the liveness window) run
  # on this host alone through pf_Launch. W17 to W26 in tests/tools/lanes.txt.
  # RF-1 leaf_killed_barrier and RF-3 leaf_killed_abort hold to the decided
  # exit (9); the exit path after a campaign the lease ended at the barrier
  # with a DEAD peer on the other host is the one a DDS teardown abort
  # can end on (`TransportSendStrategy::stop() - terminating with 88 unsent
  # bytes`, then glibc's `corrupted double-linked list`, exit 134).
  set(PF_E2E_FAIL_REMOTE_LANES
    "1:leaf_killed_barrier" "2:leaf_killed_rounds" "3:leaf_killed_abort" "4:leaf_frozen"
    "5:channel_lost_in_campaign" "6:leaf_restart" "7:register_restart" "10:conductor_killed_in_campaign")
  foreach(pf_rf IN LISTS PF_E2E_FAIL_REMOTE_LANES)
    string(REPLACE ":" ";" pf_rf_pair "${pf_rf}")   # "<n>:<slug>" -- a ";" would split in the list itself
    list(GET pf_rf_pair 0 pf_rf_n)
    list(GET pf_rf_pair 1 pf_rf_slug)
    add_test(
      NAME pf_e2e_wb_fail_${pf_rf_n}_${pf_rf_slug}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_workbench.sh"
              --scenario wb-fail-${pf_rf_n} --domain 260 --inforepo-port 12360
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(pf_e2e_wb_fail_${pf_rf_n}_${pf_rf_slug} PROPERTIES
      LABELS "integration;distributed;public;e2e;lane;remote"
      RUN_SERIAL TRUE
      RESOURCE_LOCK dds_lane_260
      TIMEOUT 600
      SKIP_RETURN_CODE 77)
  endforeach()
  set(PF_E2E_FAIL_LOCAL_LANES "8:inforepo_killed" "9:leaf_excluded" "11:master_restart")
  foreach(pf_rf IN LISTS PF_E2E_FAIL_LOCAL_LANES)
    string(REPLACE ":" ";" pf_rf_pair "${pf_rf}")   # "<n>:<slug>" -- a ";" would split in the list itself
    list(GET pf_rf_pair 0 pf_rf_n)
    list(GET pf_rf_pair 1 pf_rf_slug)
    add_test(
      NAME pf_e2e_wb_fail_${pf_rf_n}_${pf_rf_slug}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_workbench.sh"
              --scenario wb-fail-${pf_rf_n} --domain 260 --inforepo-port 12360
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(pf_e2e_wb_fail_${pf_rf_n}_${pf_rf_slug} PROPERTIES
      LABELS "integration;distributed;public;e2e;lane"
      RUN_SERIAL TRUE
      RESOURCE_LOCK dds_lane_260
      TIMEOUT 600)
  endforeach()
endif()

#---------------------------------------------------------------------------
# THE RE-ANNOUNCEMENT GATE.
#
# pf_Heartbeat answers its Register's re-announcement request by the DDS
# publication that sent it, not by comparing the Register's clock with its own
# (two clocks across two hosts). The rule is pf_ReannounceGate.h, header-only with no DDS
# include, so this target links NOTHING -- registered exactly as
# pf_RegistrationAck's unit test is.
#---------------------------------------------------------------------------
if(PF_BUILD_UNIT_TESTS)

  add_executable(pf_ReannounceGate_Tests
    tests/unit/pf_ReannounceGate_Tests.cpp
  )
  target_compile_features(pf_ReannounceGate_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ReannounceGate_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pf_ReannounceGate COMMAND pf_ReannounceGate_Tests)
  set_tests_properties(pf_ReannounceGate PROPERTIES LABELS "unit;fast;public")

endif()

#---------------------------------------------------------------------------
# THE bh2u TESTS.
#
# One target per checked defect (or per file where two share a
# translation unit), each registered with the ctest label "bh2u_red":
#
#   ctest --test-dir build-tests -LE bh2u_red   # the suite without them
#   ctest --test-dir build-tests -L  bh2u_red   # these alone
#
# Each one asserts the CORRECT behaviour, and each passes. Nothing in this
# block touches product code; the source lists mirror the existing unit
# targets they sit beside.
#---------------------------------------------------------------------------
if(PF_BUILD_UNIT_TESTS)

  # The resource-child policy gate keeps a legal head policy and its
  # retries. Mirrors pf_FailurePolicy_Tests' source list.
  add_executable(bh2u_FailurePolicy_Red_Tests
    tests/unit/bh2u/bh2u_FailurePolicy_Red_Tests.cpp
    pf_FailurePolicy.cpp
  )
  target_compile_features(bh2u_FailurePolicy_Red_Tests PRIVATE cxx_std_17)
  target_include_directories(bh2u_FailurePolicy_Red_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME bh2u_FailurePolicy_Red COMMAND bh2u_FailurePolicy_Red_Tests)

  # Rule Z16 narrows a per-service-id collection by whole-entry
  # membership. Mirrors pf_ZimplStaging_Tests' source list.
  add_executable(bh2u_ZimplStaging_Red_Tests
    tests/unit/bh2u/bh2u_ZimplStaging_Red_Tests.cpp
    pf_ZimplStaging.cpp
  )
  target_compile_features(bh2u_ZimplStaging_Red_Tests PRIVATE cxx_std_17)
  target_include_directories(bh2u_ZimplStaging_Red_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME bh2u_ZimplStaging_Red COMMAND bh2u_ZimplStaging_Red_Tests)

  # The objective-statement scanner tests both keyword boundaries.
  # Mirrors pf_ResourceDrive_Tests' source list.
  add_executable(bh2u_ResourceDrive_Red_Tests
    tests/unit/bh2u/bh2u_ResourceDrive_Red_Tests.cpp
    pf_ResourceDrive.cpp
  )
  target_compile_features(bh2u_ResourceDrive_Red_Tests PRIVATE cxx_std_17)
  target_include_directories(bh2u_ResourceDrive_Red_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME bh2u_ResourceDrive_Red COMMAND bh2u_ResourceDrive_Red_Tests)

endif()

if(PF_BUILD_PROBLEM_INPUT_TESTS)

  # The service->child index refuses a second child on a held id.
  # Mirrors pf_ResponseTable_Tests' source list.
  add_executable(bh2u_ResponseTable_Red_Tests
    tests/unit/bh2u/bh2u_ResponseTable_Red_Tests.cpp
    pf_ResponseTable.cpp
    pf_ResourceEnvelope_Types.cpp
  )
  target_compile_features(bh2u_ResponseTable_Red_Tests PRIVATE cxx_std_17)
  target_include_directories(bh2u_ResponseTable_Red_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(bh2u_ResponseTable_Red_Tests PRIVATE pf_problem_input)
  add_test(NAME bh2u_ResponseTable_Red COMMAND bh2u_ResponseTable_Red_Tests)

  # A wrong-typed JSON number is refused at parse, not coerced to 0.0.
  # Mirrors pf_ResourceEnvelopeTypesTests' source list.
  add_executable(bh2u_ResourceEnvelope_Red_Tests
    tests/unit/bh2u/bh2u_ResourceEnvelope_Red_Tests.cpp
    pf_ResourceEnvelope_Types.cpp
  )
  target_compile_features(bh2u_ResourceEnvelope_Red_Tests PRIVATE cxx_std_17)
  target_include_directories(bh2u_ResourceEnvelope_Red_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(bh2u_ResourceEnvelope_Red_Tests PRIVATE pf_problem_input)
  add_test(NAME bh2u_ResourceEnvelope_Red COMMAND bh2u_ResourceEnvelope_Red_Tests)

  # The substitution sentinels survive a round trip (signed both ways).
  # Mirrors pf_ResultsTypesTests' source list.
  add_executable(bh2u_ResultsTypes_Red_Tests
    tests/unit/bh2u/bh2u_ResultsTypes_Red_Tests.cpp
    pf_Results_Types.cpp
  )
  target_compile_features(bh2u_ResultsTypes_Red_Tests PRIVATE cxx_std_17)
  target_include_directories(bh2u_ResultsTypes_Red_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(bh2u_ResultsTypes_Red_Tests PRIVATE pf_problem_input)
  add_test(NAME bh2u_ResultsTypes_Red COMMAND bh2u_ResultsTypes_Red_Tests)

endif()

if(PF_BUILD_UNIT_TESTS)

  # An engine that advertises caps().lp must solve an LP (cbc does not advertise it).
  # Source list mirrors pf_EngineHighs_Parity_Tests minus the HiGHS half: the
  # registry plus every wrapper it can construct.
  add_executable(bh2u_SolverEngine_Red_Tests
    tests/unit/bh2u/bh2u_SolverEngine_Red_Tests.cpp
    pf_SolverEngine.cpp
    pf_Engine_Clp.cpp
    pf_Engine_Cbc.cpp
    pf_Engine_Symphony.cpp
    pf_Engine_Highs.cpp
    pf_Engine_CuOpt.cpp
    pf_BendersCuts.cpp
    pf_ResourceEnvelope_Types.cpp
    pf_Json.cpp
    pf_Hash.cpp
  )
  target_compile_features(bh2u_SolverEngine_Red_Tests PRIVATE cxx_std_17)
  target_include_directories(bh2u_SolverEngine_Red_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
      ${HIGHS_INCLUDE_DIR}
  )
  target_link_libraries(bh2u_SolverEngine_Red_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
      ${COIN_OR_LIB_DIR}/libCgl.so
      ${COIN_OR_LIB_DIR}/libOsi.so
      ${HIGHS_LIBRARY}
      ${CMAKE_DL_LIBS}
  )
  add_test(NAME bh2u_SolverEngine_Red COMMAND bh2u_SolverEngine_Red_Tests)

  # The column-bound snapshot is copied, not aliased to the live arrays.
  # Mirrors pf_BendersCuts_Tests' source list exactly.
  add_executable(bh2u_BendersCuts_Red_Tests
    tests/unit/bh2u/bh2u_BendersCuts_Red_Tests.cpp
    pf_BendersCuts.cpp
    pf_ResourceEnvelope_Types.cpp
    pf_Json.cpp
    pf_Hash.cpp
  )
  target_compile_features(bh2u_BendersCuts_Red_Tests PRIVATE cxx_std_17)
  target_include_directories(bh2u_BendersCuts_Red_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
  )
  target_link_libraries(bh2u_BendersCuts_Red_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
  )
  add_test(NAME bh2u_BendersCuts_Red COMMAND bh2u_BendersCuts_Red_Tests)

endif()

if(PF_BUILD_UNIT_TESTS)

  # The outcome keeps an undefined gap undefined, and a cut with no usable
  # childIndex is installed unmeasured. Mirrors
  # pf_BendersMaster_Tests' source list, including the engine seam that target
  # picks up from ${pf_engine_seam_sources}.
  add_executable(bh2u_BendersMaster_Red_Tests
    tests/unit/bh2u/bh2u_BendersMaster_Red_Tests.cpp
    pf_BendersMaster.cpp
    pf_BendersCuts.cpp
    pf_ResourceEnvelope_Types.cpp
    pf_Results_Types.cpp
    pf_Json.cpp
    pf_Hash.cpp
    ${pf_engine_seam_sources}
  )
  target_compile_features(bh2u_BendersMaster_Red_Tests PRIVATE cxx_std_17)
  target_include_directories(bh2u_BendersMaster_Red_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
      ${HIGHS_INCLUDE_DIR}
  )
  target_link_libraries(bh2u_BendersMaster_Red_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
      ${COIN_OR_LIB_DIR}/libCgl.so
      ${COIN_OR_LIB_DIR}/libOsi.so
      ${HIGHS_LIBRARY}
      ${CMAKE_DL_LIBS}
  )
  add_test(NAME bh2u_BendersMaster_Red COMMAND bh2u_BendersMaster_Red_Tests)

  # The results plane. pf_Results_Gateway.cpp
  # includes MessengerTypeSupportImpl.h, so this target needs the same OpenDDS
  # toolchain pf_Graph_Tests and pf_Commands_Tests take, and takes it the same
  # way.
  add_executable(bh2u_ResultsGateway_Red_Tests
    tests/unit/bh2u/bh2u_ResultsGateway_Red_Tests.cpp
    pf_Results_Gateway.cpp
    pf_Results_Types.cpp
    pf_Command.cpp
    pf_Commands.cpp
  )
  OPENDDS_TARGET_SOURCES(bh2u_ResultsGateway_Red_Tests Messenger.idl)
  pf_common_target_setup(bh2u_ResultsGateway_Red_Tests)
  target_include_directories(bh2u_ResultsGateway_Red_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(bh2u_ResultsGateway_Red_Tests PRIVATE pf_problem_input)
  add_test(NAME bh2u_ResultsGateway_Red COMMAND bh2u_ResultsGateway_Red_Tests)

  # Rules of a results envelope on its way to the application, each a named
  # test on the gateway's and the envelope's own functions (the payload cap,
  # the decoder). The same sources and toolchain as the target above.
  add_executable(pf_ResultsRules_Tests
    tests/unit/pf_ResultsRules_Tests.cpp
    pf_Results_Gateway.cpp
    pf_Results_Types.cpp
    pf_Command.cpp
    pf_Commands.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_ResultsRules_Tests Messenger.idl)
  pf_common_target_setup(pf_ResultsRules_Tests)
  target_include_directories(pf_ResultsRules_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_ResultsRules_Tests PRIVATE pf_problem_input)
  foreach(pf_results_rule
          "pf_PayloadCapKeepsUnprovenWord=cap_unproven"
          "pf_PayloadCapKeepsBoundCondition=cap_bound_note"
          "pf_PayloadCapNeverDropsAbsentMarker=cap_absent_marker"
          "pf_EnvelopeWithoutItsNumbersIsRefused=parse_numbers"
          "pf_EnvelopeWithoutAScopeIsRefused=parse_scope"
          "pf_SummaryShowsNoNumberForAnAbsentValue=summary_absent"
          "pf_PayloadCapKeepsTheBoundsReason=cap_bound_reason"
          "pf_DecoderReadsBackTheShedUnprovenNodes=parse_shed_unproven"
          "pf_UnknownNodeProofWordIsNotAProof=parse_unknown_word"
          "pf_MalformedNestedNumberIsRefused=parse_nested_numbers"
          "pf_EveryOutcomeReadsTheSameThroughEveryReader=round_trip")
    string(REPLACE "=" ";" pf_results_rule_pair "${pf_results_rule}")
    list(GET pf_results_rule_pair 0 pf_results_rule_name)
    list(GET pf_results_rule_pair 1 pf_results_rule_case)
    add_test(NAME ${pf_results_rule_name} COMMAND pf_ResultsRules_Tests ${pf_results_rule_case})
    set_tests_properties(${pf_results_rule_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  # The application's outputs: an unreadable results document and an unwritable second submission's outputs are exit
  # 14; the console shows the answer's proof word and contract. Both compiled from the product's sources.
  add_test(NAME pf_UnreadableAppendTargetIsNotWritten
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_UnreadableAppendTarget_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_UnreadableAppendTargetIsNotWritten PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)
  add_test(NAME pf_ConsoleShowsTheProofWord
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_ConsoleProofWord_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_ConsoleShowsTheProofWord PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)

  # Rules of the application's side (pf_ClientRules.h, pf_Submit_Flow.h,
  # pf_RuntimeTopology.h), each a named test on the functions pf_App's flow
  # calls. No DDS entity is created; the sources are the target above's.
  add_executable(pf_ClientRules_Tests
    tests/unit/pf_ClientRules_Tests.cpp
    pf_Results_Gateway.cpp
    pf_Results_Types.cpp
    pf_Command.cpp
    pf_Commands.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_ClientRules_Tests Messenger.idl)
  pf_common_target_setup(pf_ClientRules_Tests)
  target_include_directories(pf_ClientRules_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_ClientRules_Tests PRIVATE pf_problem_input)
  foreach(pf_client_rule
          "pf_ConsolePrintsNoneForAnAbsentValue=console_absent"
          "pf_ConsoleSaysHowADegradedBlockWasAnswered=console_degraded"
          "pf_VariableFilterKeepsTheSolversNameOfADeclaredVariable=variable_filter"
          "pf_DataRecordDoesNotFailANode=data_record"
          "pf_UpdatedExplicitPlacementIsTheSnapshots=updated_placement"
          "pf_CommandToAllSkipsInProcessBlocks=command_all"
          "pf_QueryNeverTakesADocumentsOwnService=query_own_ids"
          "pf_CommandToAllReachesOnlyItsVerbsNodes=command_verb"
          "pf_GateCountsOnlyPlacedMasters=gate_placed"
          "pf_SnapshotNeverReplacesNewerRevision=snapshot_newer"
          "pf_FailedOutputWriteIsNotSuccess=output_write"
          "pf_PlacedServicesAreAskedById=placed_by_id")
    string(REPLACE "=" ";" pf_client_rule_pair "${pf_client_rule}")
    list(GET pf_client_rule_pair 0 pf_client_rule_name)
    list(GET pf_client_rule_pair 1 pf_client_rule_case)
    add_test(NAME ${pf_client_rule_name} COMMAND pf_ClientRules_Tests ${pf_client_rule_case})
    set_tests_properties(${pf_client_rule_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()
  # The two advertised help forms: the usage, and exit 0 (the exit code is the test: a usage error prints the usage
  # too, after its diagnostic, and exits 4).
  add_test(NAME pf_CommandHelpIsTheUsage COMMAND pf_App --command --help)
  set_tests_properties(pf_CommandHelpIsTheUsage PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_UpdateHelpIsTheUsage COMMAND pf_App --update --help)
  set_tests_properties(pf_UpdateHelpIsTheUsage PROPERTIES LABELS "unit;fast;public")

  # The client's identity: the collector completes
  # only on its own submission's envelope, and the registry gate opens only on
  # the reply to its own query. The same OpenDDS toolchain as the target above,
  # plus pf_Utilize.cpp, which no other unit target compiles.
  add_executable(pf_ClientIdentity_Tests
    tests/unit/pf_ClientIdentity_Tests.cpp
    pf_Results_Gateway.cpp
    pf_Results_Types.cpp
    pf_Command.cpp
    pf_Commands.cpp
    pf_Utilize.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_ClientIdentity_Tests Messenger.idl)
  pf_common_target_setup(pf_ClientIdentity_Tests)
  target_include_directories(pf_ClientIdentity_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_ClientIdentity_Tests PRIVATE pf_problem_input)
  add_test(NAME pf_ClientIdentity COMMAND pf_ClientIdentity_Tests)

  # The DecompApp's getters. pf_DecompApp.cpp compiles only
  # with the RMP service's sources (it reaches the solver manager and through
  # it the wire types), so this target takes pf_RmpService's own list less its
  # main, and the RMP service's link line. No DDS entity is created.
  get_target_property(pf_decompapp_unit_sources pf_RmpService SOURCES)
  list(REMOVE_ITEM pf_decompapp_unit_sources App_Rmp_Service.cpp)
  add_executable(pf_DecompAppGetters_Tests
    tests/unit/pf_DecompAppGetters_Tests.cpp
    ${pf_decompapp_unit_sources}
  )
  foreach(pf_decompapp_unit_property
          INCLUDE_DIRECTORIES LINK_LIBRARIES LINK_DIRECTORIES COMPILE_DEFINITIONS
          COMPILE_OPTIONS COMPILE_FEATURES)
    get_target_property(pf_decompapp_unit_value pf_RmpService ${pf_decompapp_unit_property})
    if(pf_decompapp_unit_value)
      set_property(TARGET pf_DecompAppGetters_Tests
                   PROPERTY ${pf_decompapp_unit_property} ${pf_decompapp_unit_value})
    endif()
  endforeach()
  add_test(NAME pf_DecompAppGetters COMMAND pf_DecompAppGetters_Tests)
  set_tests_properties(pf_DecompAppGetters PROPERTIES LABELS "unit;fast;public")

  # Rules of the decomposition application, each held on the application's
  # own function over a small model the case builds. The same sources and
  # link line as the getters' target; access control is off for the test's
  # own file, which reads and sets the application's state.
  add_executable(pf_DecompAppRules_Tests
    tests/unit/pf_DecompAppRules_Tests.cpp
    ${pf_decompapp_unit_sources}
  )
  foreach(pf_decompapp_unit_property
          INCLUDE_DIRECTORIES LINK_LIBRARIES LINK_DIRECTORIES COMPILE_DEFINITIONS
          COMPILE_OPTIONS COMPILE_FEATURES)
    get_target_property(pf_decompapp_unit_value pf_RmpService ${pf_decompapp_unit_property})
    if(pf_decompapp_unit_value)
      set_property(TARGET pf_DecompAppRules_Tests
                   PROPERTY ${pf_decompapp_unit_property} ${pf_decompapp_unit_value})
    endif()
  endforeach()
  set_source_files_properties(tests/unit/pf_DecompAppRules_Tests.cpp
                              PROPERTIES COMPILE_OPTIONS "-fno-access-control")
  add_test(NAME pf_AbsentRuleOneMagnitude COMMAND pf_DecompAppRules_Tests absent_rule)
  set_tests_properties(pf_AbsentRuleOneMagnitude PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_LedgerSelectsAllCoordinates COMMAND pf_DecompAppRules_Tests ledger_single)
  set_tests_properties(pf_LedgerSelectsAllCoordinates PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_SeedResetsContractState COMMAND pf_DecompAppRules_Tests contract_state)
  set_tests_properties(pf_SeedResetsContractState PROPERTIES LABELS "unit;fast;public"
    ENVIRONMENT "PF_CONFIG=pf.oracle.point_contract=1e-6")
  add_test(NAME pf_RelayKeepsSmallEntries COMMAND pf_DecompAppRules_Tests relay_part)
  set_tests_properties(pf_RelayKeepsSmallEntries PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_DualZeroRepairsBelowBand COMMAND pf_DecompAppRules_Tests dual_zero)
  set_tests_properties(pf_DualZeroRepairsBelowBand PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_WindowProbeKeepsRefutation COMMAND pf_DecompAppRules_Tests probe_refutation)
  set_tests_properties(pf_WindowProbeKeepsRefutation PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_CandidateMemoFollowsModel COMMAND pf_DecompAppRules_Tests candidate_memo)
  set_tests_properties(pf_CandidateMemoFollowsModel PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_CandidateMemoTellsCollidingPointsApart COMMAND pf_DecompAppRules_Tests candidate_key)
  set_tests_properties(pf_CandidateMemoTellsCollidingPointsApart PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_RerunForgetsAPriceBelowUnderContract COMMAND pf_DecompAppRules_Tests rerun_contract)
  set_tests_properties(pf_RerunForgetsAPriceBelowUnderContract PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_RerunStartsClean COMMAND pf_DecompAppRules_Tests rerun_clean)
  set_tests_properties(pf_RerunStartsClean PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_RerunForgetsTheRoundZeroStep COMMAND pf_DecompAppRules_Tests rerun_round_zero)
  set_tests_properties(pf_RerunForgetsTheRoundZeroStep PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_CandidateMemoReusesOnlyAcceptance COMMAND pf_DecompAppRules_Tests candidate_refusal)
  set_tests_properties(pf_CandidateMemoReusesOnlyAcceptance PROPERTIES LABELS "unit;fast;public")
  # DIP's feasibility hook and the exact-incumbent selector, compiled from the product's source with stand-ins.
  add_test(NAME pf_FeasibilityHookApprovesOnlyItsPoint
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_HookApprovesItsOwnPoint_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_FeasibilityHookApprovesOnlyItsPoint PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  add_test(NAME pf_ExactIncumbentIsChecked
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_ExactSelectionIsChecked_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_ExactIncumbentIsChecked PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # The linear root's round-zero offers and the hook's tail, compiled from the product's source with stand-ins.
  add_test(NAME pf_RoundZeroFilesOnlyCheckedPoints
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_RoundZeroFilesOnlyCheckedPoints_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_RoundZeroFilesOnlyCheckedPoints PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)
  # A valid bound above a checked incumbent: the window's bound raiser, compiled from the product's header.
  add_test(NAME pf_ContradictoryBoundIsNotAClosedGap
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_ContradictoryBoundIsRefused_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_ContradictoryBoundIsNotAClosedGap PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # A campaign's start retires an earlier campaign's .sol: DecompAuto's entry, compiled from the product's source.
  add_test(NAME pf_EarlierSolutionFileIsRetired
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_SolutionFileRetired_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_EarlierSolutionFileIsRetired PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # The running valid bound in phase I: pfRunningUpdate, compiled from the product's header.
  add_test(NAME pf_RunningBoundReadsPhaseTwoOnly
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_RunningBoundPhaseTwo_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_RunningBoundReadsPhaseTwoOnly PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # The closing census and the batch it reads: its gate, compiled from the product's source.
  add_test(NAME pf_ImprovingBatchMakesNoClosingClaim
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_ImprovingBatchMakesNoClosingClaim_Tests.py"
            --source "${CMAKE_CURRENT_SOURCE_DIR}/pf_DecompApp.cpp" --compiler "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_ImprovingBatchMakesNoClosingClaim PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # A proven reply whose carried bound lies below its point keeps the round inexact: the round's lambdas, compiled.
  add_test(NAME pf_ProvenIntervalKeepsItsLowerEndpoint
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_ProvenIntervalKeepsLowerEndpoint_Tests.py"
            --root "${CMAKE_CURRENT_SOURCE_DIR}" --compiler "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_ProvenIntervalKeepsItsLowerEndpoint PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # The phase-I bound an inexact infeasible node is judged by takes each block's lower endpoint: its block, compiled.
  add_test(NAME pf_PhaseOneBoundTakesTheLowerEndpoints
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_PhaseOneBoundFormation_Tests.py"
            --root "${CMAKE_CURRENT_SOURCE_DIR}" --compiler "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_PhaseOneBoundTakesTheLowerEndpoints PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # Every envelope a master publishes carries the honest end's facts: the publisher's blocks, compiled.
  add_test(NAME pf_RequestedMidEnvelopeIsHonest
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_MidEnvelopeHonesty_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_RequestedMidEnvelopeIsHonest PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)
  # An infeasible or unbounded end over a stand-in claims nothing of the original problem: the stand-in block, compiled.
  add_test(NAME pf_StandInEndClaimsNothing
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_StandInEndClaimsNothing_Tests.py"
            --root "${CMAKE_CURRENT_SOURCE_DIR}" --compiler "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_StandInEndClaimsNothing PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # The pricing-ceiling handler publishes the running result it holds: its region, compiled.
  add_test(NAME pf_PricingCeilingCarriesOnlyItsRunningResult
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_PricingCeilingResult_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_PricingCeilingCarriesOnlyItsRunningResult PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # A bound's shipped-models condition travels with it; a window bound names what it used: the rules, compiled.
  add_test(NAME pf_ConditionTravelsWithTheBound
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_ConditionTravelsWithBound_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_ConditionTravelsWithTheBound PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  add_test(NAME pf_WindowBoundSaysWhatItUsed
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_WindowBoundWord_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_WindowBoundSaysWhatItUsed PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # A mid's proven reply describes the point it transmits: its certificate, compiled.
  add_test(NAME pf_MidProofMatchesTheSentPoint
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_MidSentPrice_Tests.py"
            --root "${CMAKE_CURRENT_SOURCE_DIR}" --compiler "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_MidProofMatchesTheSentPoint PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # The row checks see a violation through cancellation: the point check and the recount, compiled.
  add_test(NAME pf_RowCheckSeesThroughCancellation
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_RowActivityEnclosure_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_RowCheckSeesThroughCancellation PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # The oracle's slice validation judges a block's rows as every point check does, gathered or local.
  add_test(NAME pf_SliceValidationSeesThroughCancellation
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_SliceValidationRows_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_SliceValidationSeesThroughCancellation PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # The engine bridges keep a finite large bound finite: the bridges and the recounts, compiled.
  add_test(NAME pf_EnginesKeepAFiniteLargeBound
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_EngineBoundTransfer_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_EnginesKeepAFiniteLargeBound PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)
  # The dual step repairs a free column's reduced cost first and takes what remains into the bound at the column's
  # implied bound from the node's fused LP, each term's class on the record: dualStepPrepare, compiled.
  add_test(NAME pf_DualStepResidualTakesItsImpliedBound
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_DualStepRepairFirst_Tests.py"
            --source "${CMAKE_CURRENT_SOURCE_DIR}/pf_DecompApp.cpp" --compiler "${CMAKE_CXX_COMPILER}"
            --include "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_DualStepResidualTakesItsImpliedBound PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # The strict point check sums a row in its outward enclosure and judges it against the side it is beyond.
  add_test(NAME pf_StrictPointSeesThroughCancellation
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_StrictPointCheckRows_Tests.py"
            --root "${CMAKE_CURRENT_SOURCE_DIR}" --compiler "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_StrictPointSeesThroughCancellation PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # A row of a point check is judged by its activity's enclosure where that can tell, and by its exact activity where
  # it cannot (pf_RowCheck.h, on the cut layer's exact sum).
  add_executable(pf_RowCheck_Tests tests/unit/pf_RowCheck_Tests.cpp)
  target_compile_features(pf_RowCheck_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_RowCheck_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  foreach(pf_row_rule
      "pf_RowWithinItsBracketPasses:within"
      "pf_RowNearEndBeyondItsSideIsRefused:near_end"
      "pf_CancellingRowIsSettledExactly:cancellation"
      "pf_BalanceRowIsSettledExactly:balance"
      "pf_BalanceRowWithinItsToleranceExactly:balance_within"
      "pf_BalanceRowBeyondItsToleranceExactly:balance_beyond"
      "pf_ProductErrorDecidesARow:product_error"
      "pf_NonFiniteRowIsAViolation:non_finite"
      "pf_RangedRowKeepsTheSideRule:ranged"
      "pf_RowWithoutAnExactSumIsAViolation:unknown"
      "pf_RowCheckRecordsTheRowsSettledExactly:record"
      "pf_RowBeyondItsRoundedLimitIsRefused:rounded_limit")
    string(REPLACE ":" ";" pf_row_pair "${pf_row_rule}")
    list(GET pf_row_pair 0 pf_row_name)
    list(GET pf_row_pair 1 pf_row_case)
    add_test(NAME ${pf_row_name} COMMAND pf_RowCheck_Tests ${pf_row_case})
    set_tests_properties(${pf_row_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()
  # An auxiliary LP solve of the oracle runs under the engine limit the request names, and under none where none is.
  add_test(NAME pf_AuxiliarySolvesKeepTheRequestsCap
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_AuxiliarySolveCap_Tests.py"
            --source "${CMAKE_CURRENT_SOURCE_DIR}/pf_DecompApp.cpp" --compiler "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_AuxiliarySolvesKeepTheRequestsCap PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)
  # The gathered relaxation's solve runs under the engine limit the request names, and says when the limit ended it.
  add_executable(pf_GatheredRelaxationLimit_Tests tests/unit/pf_GatheredRelaxationLimit_Tests.cpp pf_WindowBound.cpp)
  target_compile_features(pf_GatheredRelaxationLimit_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_GatheredRelaxationLimit_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR} ${COIN_OR_INCLUDE_DIR})
  target_link_libraries(pf_GatheredRelaxationLimit_Tests PRIVATE ${coinor_rmp_libs} ${COIN_OR_LIB_DIR}/libOsiClp.so ${COIN_OR_LIB_DIR}/libClp.so)
  add_test(NAME pf_GatheredRelaxationKeepsTheLimit COMMAND pf_GatheredRelaxationLimit_Tests)
  set_tests_properties(pf_GatheredRelaxationKeepsTheLimit PROPERTIES LABELS "unit;fast;public")
  # The cuOpt adapter releases every native handle when a result allocation throws: the source compiled whole with a
  # library stand-in that counts live handles.
  add_test(NAME pf_CuOptReleasesHandlesOnThrow
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_CuOptOwnership_Tests.py"
            --source "${CMAKE_CURRENT_SOURCE_DIR}/pf_Engine_CuOpt.cpp" --compiler "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_CuOptReleasesHandlesOnThrow PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)
  # The confirmation, the descendant revision, the dense hull, the integer lift and the warm seeding, compiled.
  add_test(NAME pf_ConfirmationChecksTheSentPoint
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_SentPointConfirmation_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_ConfirmationChecksTheSentPoint PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)
  # A failed write's retry waits only while its campaign can still publish: the wait on a clock the test moves.
  add_executable(pf_RetryWait_Tests tests/unit/pf_RetryWait_Tests.cpp)
  target_compile_features(pf_RetryWait_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_RetryWait_Tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME pf_RetryStopsAtTheCampaignsEnd COMMAND pf_RetryWait_Tests)
  set_tests_properties(pf_RetryStopsAtTheCampaignsEnd PROPERTIES LABELS "unit;fast;public")

  # Ownership, lifetimes and shutdown, each check compiling the product's own source with stand-ins.
  add_test(NAME pf_SolutionListenerPointerIsPublished
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_SolutionListenerPublication_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_SolutionListenerPointerIsPublished PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
  add_test(NAME pf_QueuedMidModulesFreeTheirCollections
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_QueuedModuleOwnership_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_QueuedMidModulesFreeTheirCollections PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
  add_test(NAME pf_ServiceCleanupRetiresTheBendersMaster
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_BendersShutdown_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_ServiceCleanupRetiresTheBendersMaster PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
  add_test(NAME pf_FarmWorkerFailureDropsOnlyItsCandidate
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_FarmWorkerBoundary_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_FarmWorkerFailureDropsOnlyItsCandidate PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
  add_test(NAME pf_RequiredSetupStopsAtTheFirstFailure
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_RequiredSetupStopsAtTheFirstFailure_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_RequiredSetupStopsAtTheFirstFailure PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
  add_test(NAME pf_ThrowingReplacementLeavesNoDanglingOwner
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_ModelReplacement_Tests.py"
            --source "${CMAKE_CURRENT_SOURCE_DIR}" --compiler "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_ThrowingReplacementLeavesNoDanglingOwner PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
  add_test(NAME pf_ControlIsAppliedBetweenModules
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_MainLoopControl_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/App_Rmp_Service.cpp" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_ControlIsAppliedBetweenModules PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
  add_test(NAME pf_StopAdmitsNoFurtherSolve
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_MidStopAdmitsNoSolve_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_StopAdmitsNoFurtherSolve PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
  add_test(NAME pf_FarmStopAdmitsNoFurtherVariant
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_FarmStop_Tests.py"
            --source "${CMAKE_CURRENT_SOURCE_DIR}/pf_SubprobService_Solver_Manager.cpp" --compiler "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_FarmStopAdmitsNoFurtherVariant PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
  add_test(NAME pf_FailedParticipantStillShutsDown
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_ParticipantFailureCleanup_Tests.py"
            --source "${CMAKE_CURRENT_SOURCE_DIR}" --compiler "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_FailedParticipantStillShutsDown PROPERTIES LABELS "unit;fast;public" TIMEOUT 300)
  # A mixture whose first hull mix sits at the band's edge is completed by the mix nearest the sent coordinates.
  add_test(NAME pf_MixtureIsCompletedByTheNearestMix
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_NearestMixCompletion_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_MixtureIsCompletedByTheNearestMix PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)
  add_test(NAME pf_ChangedDescendantRetiresTheAncestorsModel
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_DescendantModelRevision_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_ChangedDescendantRetiresTheAncestorsModel PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)
  add_test(NAME pf_DenseHullKeepsPrivateCompletion
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_DenseHullCompletion_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_DenseHullKeepsPrivateCompletion PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)
  add_test(NAME pf_MixedPointAsksItsDescendants
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_IntegerLiftConfirmation_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_MixedPointAsksItsDescendants PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)
  add_test(NAME pf_RetainedBasisKeepsItsCoordinates
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_WarmSourceCoordinates_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_RetainedBasisKeepsItsCoordinates PROPERTIES LABELS "unit;fast;public" TIMEOUT 180)
  add_test(NAME pf_StaleChildLeavesNoWarmStateBehind COMMAND pf_DecompAppRules_Tests stale_block)
  set_tests_properties(pf_StaleChildLeavesNoWarmStateBehind PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_RoundZeroShutByDeclaredCopyRows COMMAND pf_DecompAppRules_Tests copy_rows_declared)
  set_tests_properties(pf_RoundZeroShutByDeclaredCopyRows PROPERTIES LABELS "unit;fast;public"
    ENVIRONMENT "PF_CONFIG=pf.contract.copies_are_relaxations=1")
  add_test(NAME pf_RoundZeroShutByModelMismatchCopyRows COMMAND pf_DecompAppRules_Tests copy_rows_mismatch)
  set_tests_properties(pf_RoundZeroShutByModelMismatchCopyRows PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_RoundZeroShutByCopyRowNotImplied COMMAND pf_DecompAppRules_Tests copy_rows_not_implied)
  set_tests_properties(pf_RoundZeroShutByCopyRowNotImplied PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_RoundZeroShutByAnyMidChildCopyRows COMMAND pf_DecompAppRules_Tests copy_rows_every_child)
  set_tests_properties(pf_RoundZeroShutByAnyMidChildCopyRows PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_RoundZeroGateReadsItsOwnSeed COMMAND pf_DecompAppRules_Tests round_zero_keep)
  set_tests_properties(pf_RoundZeroGateReadsItsOwnSeed PROPERTIES LABELS "unit;fast;public")
  # The readiness call site, compiled from the product's source with stand-ins for what it reads.
  add_test(NAME pf_TerminalReadinessStartsNoRepair
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_ReadinessEndsRepair_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_TerminalReadinessStartsNoRepair PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)

  # Rules of a master's pricing round, of a node's close and of the gathered
  # model, each held on the function the product calls. The same sources
  # and link line as the two targets above; access control is off for the
  # test's own file.
  add_executable(pf_PricingRules_Tests
    tests/unit/pf_PricingRules_Tests.cpp
    ${pf_decompapp_unit_sources}
  )
  foreach(pf_decompapp_unit_property
          INCLUDE_DIRECTORIES LINK_LIBRARIES LINK_DIRECTORIES COMPILE_DEFINITIONS
          COMPILE_OPTIONS COMPILE_FEATURES)
    get_target_property(pf_decompapp_unit_value pf_RmpService ${pf_decompapp_unit_property})
    if(pf_decompapp_unit_value)
      set_property(TARGET pf_PricingRules_Tests
                   PROPERTY ${pf_decompapp_unit_property} ${pf_decompapp_unit_value})
    endif()
  endforeach()
  set_source_files_properties(tests/unit/pf_PricingRules_Tests.cpp
                              PROPERTIES COMPILE_OPTIONS "-fno-access-control")
  foreach(pf_pricing_rule
          "pf_GatherKeepsSiblingPrivateColumnsApart=gather_private"
          "pf_GatherTakesTighterChildBound=gather_bounds"
          "pf_GatherChunksAgreeOnTotal=gather_chunks"
          "pf_GatheredModelRefusesBadNumbers=gather_numbers"
          "pf_VerifierPricesBlockColumnsOnly=verifier_block"
          "pf_VerifierUsesTheAlgorithmsInequality=verifier_inequality"
          "pf_RiderOriginIsJudgedByAlpha=rider_origin"
          "pf_MalformedRiderSettlesNothing=rider_unreadable"
          "pf_ReaskWordNeedsItsColumn=reask_word"
          "pf_ReaskLoopSeesBoundProgress=reask_fingerprint"
          "pf_ReaskCutIsCounted=reask_cut"
          "pf_WindowCutNeedsEveryBlock=window_cut"
          "pf_BasisOnlyBlockIsSeeded=warm_seed_blocks"
          "pf_SliceKeepsItsTinyEntry=slice_tiny"
          "pf_SeedReplayKeepsCoordinates=seed_replay"
          "pf_StaleChildDropsWarmPoints=stale_warm"
          "pf_TakenBackSeedForgetsItsOrigin=seed_origin"
          "pf_NodeBoundSettlesOnAbsoluteGap=node_bound"
          "pf_ClaimsRetractInPhaseTwoOnly=claims_phase"
          "pf_BudgetCloseReadsPhaseTwoBoundOnly=budget_bound"
          "pf_AcceptedPointSolvesOnlyAnEndedNode=accepted_point_close"
          "pf_AbsentOpenBoundStaysAbsent=open_bound"
          "pf_RootIsNotPrunedBeforePricing=root_prune"
          "pf_TerminalRoundNeedsNoImprovingColumn=terminal_round"
          "pf_UnbuildableBlockMeetsItsPolicy=build_failure"
          "pf_LocalBlockHasKeepAliveSource=local_keepalive"
          "pf_ProbeThreadCatchesItsFailure=probe_threads"
          "pf_PolishSolveTakesItsLimit=polish_limit"
          "pf_FusedAssemblyOwnsItsObjects=scope_owner"
          "pf_MidAnswersUnderContract=mid_contract"
          "pf_MovedModelWithholdsFiledBound=moved_model"
          "pf_PoolWidthRefusesASign=pool_malformed"
          "pf_PoolSelectRefusesTrailingCharacters=pool_malformed"
          "pf_NewSubmissionCountsItsCampaignsFromOne=pool_ordinal"
          "pf_HonestBoundSuffixTakesFiniteNumbersOnly=honest_bound"
          "pf_VerifierRefusesAClaimThatIsNotANumber=verifier_nan_claim")
    string(REPLACE "=" ";" pf_pricing_rule_pair "${pf_pricing_rule}")
    list(GET pf_pricing_rule_pair 0 pf_pricing_rule_name)
    list(GET pf_pricing_rule_pair 1 pf_pricing_rule_case)
    add_test(NAME ${pf_pricing_rule_name} COMMAND pf_PricingRules_Tests ${pf_pricing_rule_case})
    set_tests_properties(${pf_pricing_rule_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()
  set_tests_properties(pf_PoolWidthRefusesASign PROPERTIES ENVIRONMENT "PF_TEST_POOL_SELECT=-1")
  set_tests_properties(pf_PoolSelectRefusesTrailingCharacters PROPERTIES ENVIRONMENT "PF_TEST_POOL_SELECT=3:7extra")

  # Rules of a leaf's answers and of the modules it takes, held on the
  # function the leaf's manager calls and, where it can be reached without a
  # constellation, on the manager's own member. The leaf service's sources
  # and link line; access control is off for the test's own file. A case
  # that constructs the manager does so in a directory of its own.
  get_target_property(pf_leaf_unit_sources pf_SubService SOURCES)
  list(REMOVE_ITEM pf_leaf_unit_sources App_Subprob_Service.cpp)
  add_executable(pf_LeafRules_Tests
    tests/unit/pf_LeafRules_Tests.cpp
    ${pf_leaf_unit_sources}
  )
  foreach(pf_leaf_unit_property
          INCLUDE_DIRECTORIES LINK_LIBRARIES LINK_DIRECTORIES COMPILE_DEFINITIONS
          COMPILE_OPTIONS COMPILE_FEATURES)
    get_target_property(pf_leaf_unit_value pf_SubService ${pf_leaf_unit_property})
    if(pf_leaf_unit_value)
      set_property(TARGET pf_LeafRules_Tests
                   PROPERTY ${pf_leaf_unit_property} ${pf_leaf_unit_value})
    endif()
  endforeach()
  set_source_files_properties(tests/unit/pf_LeafRules_Tests.cpp
                              PROPERTIES COMPILE_OPTIONS "-fno-access-control")
  foreach(pf_leaf_rule
          "pf_LeafProofNeedsThePricedPoint=packed_point"
          "pf_ReplyCarriesItsRequestsCampaign=reply_campaign"
          "pf_LeafConfirmsThePointAsSent=confirm_as_sent"
          "pf_ConfirmDeclinesNonFiniteCoordinate=confirm_finite"
          "pf_LeafChecksALinearPlanAtItsTolerance=confirm_linear"
          "pf_LeafFailureClearsItsPrices=failure_prices"
          "pf_RefusedSetupKeepsServedCampaign=refused_setup"
          "pf_LeafKeepsNewerHeldModule=held_update"
          "pf_RiderCertifiesWhenCandidateFails=rider_certifier"
          "pf_AllocationBoundsAreRestoredOnEveryExit=bounds_restored"
          "pf_LeafLimitFlagVetoesProof=limit_flags"
          "pf_FarmExtraWordIsItsOwn=farm_word"
          "pf_FarmWorkersFollowTheModel=farm_workers"
          "pf_FailedCommandSolveReturnsLeafToIdle=command_solve"
          "pf_QueuedPriceMeetsItsOwnCampaignsModule=queued_campaign")
    string(REPLACE "=" ";" pf_leaf_rule_pair "${pf_leaf_rule}")
    list(GET pf_leaf_rule_pair 0 pf_leaf_rule_name)
    list(GET pf_leaf_rule_pair 1 pf_leaf_rule_case)
    add_test(NAME ${pf_leaf_rule_name} COMMAND pf_LeafRules_Tests ${pf_leaf_rule_case})
    set_tests_properties(${pf_leaf_rule_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  # Rules of the distributor's answers, held on the functions the
  # OverallProblem service and the client call (a header alone).
  add_executable(pf_DistributionRules_Tests tests/unit/pf_DistributionRules_Tests.cpp)
  target_compile_features(pf_DistributionRules_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_DistributionRules_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  foreach(pf_distribution_rule
          "pf_NackCategoryFollowsItsCode=nack_category"
          "pf_UpdateNackSaysWhatWasWritten=nack_written"
          "pf_UpdateScopeCountsModulesMet=scope_met")
    string(REPLACE "=" ";" pf_distribution_rule_pair "${pf_distribution_rule}")
    list(GET pf_distribution_rule_pair 0 pf_distribution_rule_name)
    list(GET pf_distribution_rule_pair 1 pf_distribution_rule_case)
    add_test(NAME ${pf_distribution_rule_name} COMMAND pf_DistributionRules_Tests ${pf_distribution_rule_case})
    set_tests_properties(${pf_distribution_rule_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  # Rules of what a master keeps across a module, held on the master's own
  # manager where its members can be reached without a constellation. The
  # master service's sources and link line; access control is off for the
  # test's own file. Each case constructs the manager in a directory of its own.
  get_target_property(pf_master_unit_sources pf_RmpService SOURCES)
  list(REMOVE_ITEM pf_master_unit_sources App_Rmp_Service.cpp)
  add_executable(pf_MasterRules_Tests
    tests/unit/pf_MasterRules_Tests.cpp
    ${pf_master_unit_sources}
  )
  foreach(pf_master_unit_property
          INCLUDE_DIRECTORIES LINK_LIBRARIES LINK_DIRECTORIES COMPILE_DEFINITIONS
          COMPILE_OPTIONS COMPILE_FEATURES)
    get_target_property(pf_master_unit_value pf_RmpService ${pf_master_unit_property})
    if(pf_master_unit_value)
      set_property(TARGET pf_MasterRules_Tests
                   PROPERTY ${pf_master_unit_property} ${pf_master_unit_value})
    endif()
  endforeach()
  set_source_files_properties(tests/unit/pf_MasterRules_Tests.cpp
                              PROPERTIES COMPILE_OPTIONS "-fno-access-control")
  foreach(pf_master_rule
          "pf_ModelChangeDropsMidWarmState=model_change"
          "pf_ResourceMidWordIsItsOwn=mid_word"
          "pf_ResourceAdoptionRetiresPriceModel=resource_adoption"
          "pf_MidAppKeepsLocalBlocks=app_local_blocks"
          "pf_StaleRefusalIsAddressedToItsSender=stale_address"
          "pf_PausedHoldEndsOnHaltAndAbandon=pause_hold"
          "pf_StoppedMidAnswersAllocationsStopped=stopped_allocation"
          "pf_AllocationWriteFailureMeetsItsPolicy=allocation_retry"
          "pf_MidAnswersTheRequestsCampaign=mid_request_campaign"
          "pf_StatusAckReleasesOnlyItsChildsRequest=ack_mixed_generation"
          "pf_StaleControlAckLeavesTheCampaign=ack_other_campaign"
          "pf_StatusEchoKeyNamesTheCampaign=echo_key_campaign"
          "pf_AbandonInFlightLeavesTheNextCampaign=abandon_in_flight"
          "pf_ForeignSuccessLeavesNoStandIn=foreign_success"
          "pf_LateAccountTouchesNoApplication=late_account"
          "pf_LostChildStaysLostForItsCampaign=lost_child_reason"
          "pf_DepartureIsItsPublications=child_departure"
          "pf_PartialWaitLeavesTheOtherChildrenToBeAwaited=partial_wait"
          "pf_NodeStoppedInPhaseOneKeepsNoBound=node_phase1"
          "pf_NodeStoppedInPhaseTwoKeepsItsBound=node_phase2"
          "pf_NodeEndedByTheGapKeepsItsBound=node_gap")
    string(REPLACE "=" ";" pf_master_rule_pair "${pf_master_rule}")
    list(GET pf_master_rule_pair 0 pf_master_rule_name)
    list(GET pf_master_rule_pair 1 pf_master_rule_case)
    add_test(NAME ${pf_master_rule_name} COMMAND pf_MasterRules_Tests ${pf_master_rule_case})
    set_tests_properties(${pf_master_rule_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

endif()

if(PF_BUILD_UNIT_TESTS)

  # A single-dash option is refused, never swallowed as a positional word.
  # parse() lives in pf_Cli.cpp's anonymous namespace, so the test INCLUDES the
  # translation unit with main() renamed; the link line is therefore the `pf`
  # target's own (add_executable(pf pf_Cli.cpp) and its link line).
  add_executable(bh2u_Cli_Red_Tests tests/unit/bh2u/bh2u_Cli_Red_Tests.cpp)
  target_compile_features(bh2u_Cli_Red_Tests PRIVATE cxx_std_17)
  target_include_directories(bh2u_Cli_Red_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(bh2u_Cli_Red_Tests PRIVATE pf_conductor_api)
  add_test(NAME bh2u_Cli_Red COMMAND bh2u_Cli_Red_Tests)

  # A JSON client's failure carries the reply's code and message beside its detail: the front end's main() compiled
  # with a control client that supplies the replies, on the `pf` target's own link line.
  # What the front end sends the conductor for its options: paths made absolute, whole numbers checked.
  add_executable(pf_CliArguments_Tests tests/unit/pf_CliArguments_Tests.cpp)
  target_compile_features(pf_CliArguments_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_CliArguments_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_CliArguments_Tests PRIVATE pf_conductor_api)
  add_test(NAME pf_CliProfileIsAbsolute COMMAND pf_CliArguments_Tests profile_absolute
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME pf_CliWholeNumbersAreChecked COMMAND pf_CliArguments_Tests whole_numbers)
  set_tests_properties(pf_CliProfileIsAbsolute pf_CliWholeNumbersAreChecked PROPERTIES LABELS "unit;fast;public")
  add_executable(pf_CliErrorOutput_Tests tests/unit/pf_CliErrorOutput_Tests.cpp)
  target_compile_features(pf_CliErrorOutput_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_CliErrorOutput_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_CliErrorOutput_Tests PRIVATE pf_conductor_api)
  add_test(NAME pf_JsonFailureCarriesItsCodeAndReason COMMAND pf_CliErrorOutput_Tests)
  set_tests_properties(pf_JsonFailureCarriesItsCodeAndReason PROPERTIES LABELS "unit;fast;public")
  # What `pf run` prints for a run (the proof word, an answer without a proof, a failure's reason and log), and the
  # warning for a conductor option a running conductor does not apply: the front end's main() compiled with a control
  # client that answers each verb from a table.
  add_executable(pf_CliRunSummary_Tests tests/unit/pf_CliRunSummary_Tests.cpp)
  target_compile_features(pf_CliRunSummary_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_CliRunSummary_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_CliRunSummary_Tests PRIVATE pf_conductor_api)
  add_test(NAME pf_RunSummaryNamesTheAnswer COMMAND pf_CliRunSummary_Tests run_summary)
  set_tests_properties(pf_RunSummaryNamesTheAnswer PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_UnappliedConductorOptionsAreNamed COMMAND pf_CliRunSummary_Tests passthrough)
  set_tests_properties(pf_UnappliedConductorOptionsAreNamed PROPERTIES LABELS "unit;fast;public")

endif()

if(PF_BUILD_PROBLEM_INPUT_TESTS)

  # Explicit service-ID uniqueness is checked across child bindings.
  # Mirrors pf_ProblemInputAdversarialTests' link line.
  add_executable(bh2u_ProblemInput_Red_Tests
    tests/unit/bh2u/bh2u_ProblemInput_Red_Tests.cpp
  )
  target_compile_features(bh2u_ProblemInput_Red_Tests PRIVATE cxx_std_17)
  target_include_directories(bh2u_ProblemInput_Red_Tests
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(bh2u_ProblemInput_Red_Tests PRIVATE pf_problem_input)
  add_test(NAME bh2u_ProblemInput_Red COMMAND bh2u_ProblemInput_Red_Tests)

endif()

#---------------------------------------------------------------------------
# THE SAME-ANSWER REGRESSION.
#
# A block has a second place to be priced, its parent's process. The design rests on one
# invariant (LR-D memo, section c): for a given block and a given reduced-cost
# vector, a LOCAL solve returns a column a REMOTE solve of the same block would
# return, measured once by hand and made PERMANENT here: the
# fixture's three arms -- all-remote, all-local and mixed, one instance and one
# set of data files -- are run and asserted to agree with each other and with
# the monolith the agreement protocol assembles from the same document.
#
# IT ASSERTS NO OBJECTIVE VALUE, and pf_DocumentLane above shows why that is a
# different test rather than another --expect: an --expect lane reports "the
# instance's optimum changed" and "local and remote disagree" identically, and
# only the second is this feature's defect. arm == arm == monolith fails on the
# second alone.
#
# It starts three private constellations in sequence, so it takes the e2e
# class's labels and RUN_SERIAL, exactly as pf_DocumentLane does, and the same
# domain and port.
#---------------------------------------------------------------------------
if(PF_BUILD_UNIT_TESTS)
  add_test(
    NAME pf_LocalSameAnswer
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/run_local_same_answer.sh"
            --fixture "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/lr/local_leaf"
            --domain 260 --inforepo-port 12360
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_LocalSameAnswer PROPERTIES
    LABELS "integration;distributed;public"
    RUN_SERIAL TRUE
    TIMEOUT 900)
endif()

#---------------------------------------------------------------------------
# THE CHILD-MASTER-SIDE CERTIFICATE, proven in isolation.
#
# pf_BendersCuts_Tests proves the cut arithmetic and pf_BendersMaster_Tests
# proves the loop. This target proves the object those two make possible and
# neither contains: that a CONVERGED CONTINUOUS Benders master certifies to its
# Benders PARENT with a valid, tight global underestimator of its own value
# function -- and that an INTEGER one is REFUSED, with the wrong optimum it
# would otherwise produce measured alongside as the reason.
#
# A SEPARATE TARGET rather than new cases in pf_BendersMaster_Tests: a
# certificate that fails must name itself in the suite rather than arrive as
# "the loop test
# broke". Its source list mirrors bh2u_BendersMaster_Red_Tests', which is the
# self-contained form -- pf_BendersMaster.cpp resolves its engines through the
# registry, so the seam sources are compiled in here too.
#---------------------------------------------------------------------------
if(PF_BUILD_UNIT_TESTS)

  add_executable(pf_BendersCertificate_Tests
    tests/unit/pf_BendersCertificate_Tests.cpp
    pf_BendersMaster.cpp
    pf_BendersCuts.cpp
    pf_ResourceEnvelope_Types.cpp
    pf_Results_Types.cpp
    pf_Json.cpp
    pf_Hash.cpp
    ${pf_engine_seam_sources}
  )
  target_compile_features(pf_BendersCertificate_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_BendersCertificate_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
      ${HIGHS_INCLUDE_DIR}
  )
  target_link_libraries(pf_BendersCertificate_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
      ${COIN_OR_LIB_DIR}/libCgl.so
      ${COIN_OR_LIB_DIR}/libOsi.so
      ${HIGHS_LIBRARY}
      ${CMAKE_DL_LIBS}
  )

  add_test(NAME pf_BendersCertificate COMMAND pf_BendersCertificate_Tests)
  set_tests_properties(pf_BendersCertificate PROPERTIES LABELS "unit;fast;public")
  # The cost a mid certifies upward is its incumbent's, not its lower bound.
  add_test(NAME pf_MidCertifiesItsIncumbentCost COMMAND pf_BendersCertificate_Tests incumbent_cost)
  set_tests_properties(pf_MidCertifiesItsIncumbentCost PROPERTIES LABELS "unit;fast;public")

endif()

if(PF_BUILD_UNIT_TESTS)

  #-------------------------------------------------------------------------
  # THE UPWARD RESOURCE FACE, over the real wire.
  #
  # WHY THIS TARGET IS A DDS TARGET. The certificate target links no DDS at
  # all and is right not to: what it proves is arithmetic. This one's claim is
  # that the certificate TRAVELS -- that the RESOURCE_ALLOCATION reader and the
  # RESOURCE_RESPONSE writer pf_RmpService links carry it
  # between a parent and a mid with the QoS the two services actually use --
  # and a transport claim measured without a transport is not measured. So this
  # binary brings up a participant, creates both ends of both topics, and puts
  # the certificate target's own instance through them.
  #
  # It carries the FOUR face classes and nothing from either solver manager:
  # the point of the classes being DDS-thin and manager-free is that they can
  # be held by a target with no manager, and if that stopped being true for
  # either of them, this target would not link.
  #
  # RUN_SERIAL and a private InfoRepo port. Two DDS lanes must not share a box,
  # which is the standing rule for every constellation lane here; the harness
  # script owns the repo's lifetime so the lane leaves nothing behind.
  #-------------------------------------------------------------------------
  add_executable(pf_MidResourceFace_Tests
    tests/unit/pf_MidResourceFace_Tests.cpp
    pf_BendersMaster.cpp
    pf_BendersCuts.cpp
    pf_ResourceEnvelope_Types.cpp
    pf_ResourceAllocation_Writer.cpp
    pf_ResourceAllocation_Listener.cpp
    pf_ResourceAllocation_Reader.cpp
    pf_ResourceResponse_Writer.cpp
    pf_ResourceResponse_Listener.cpp
    pf_ResourceResponse_Reader.cpp
    pf_Participant.cpp
    pf_Domain.cpp
    pf_Topic.cpp
    pf_FilteredTopic.cpp
    pf_Publisher.cpp
    pf_Subscriber.cpp
    pf_Command.cpp
    pf_Commands.cpp
    pf_Results_Types.cpp
    pf_Json.cpp
    pf_Hash.cpp
    ${pf_engine_seam_sources}
  )
  OPENDDS_TARGET_SOURCES(pf_MidResourceFace_Tests Messenger.idl)
  pf_common_target_setup(pf_MidResourceFace_Tests)
  target_include_directories(pf_MidResourceFace_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
      ${HIGHS_INCLUDE_DIR}
  )
  target_link_libraries(pf_MidResourceFace_Tests
    PRIVATE
      ${coinor_rmp_libs}
      ${COIN_OR_LIB_DIR}/libOsiClp.so
      ${COIN_OR_LIB_DIR}/libClp.so
      ${COIN_OR_LIB_DIR}/libCgl.so
      ${COIN_OR_LIB_DIR}/libOsi.so
      ${HIGHS_LIBRARY}
      ${CMAKE_DL_LIBS}
  )

  add_test(
    NAME pf_MidResourceFace
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/mid_resource_face.sh
            $<TARGET_FILE:pf_MidResourceFace_Tests>
            12377
  )
  set_tests_properties(pf_MidResourceFace PROPERTIES
    LABELS "unit;integration;public"
    RUN_SERIAL TRUE
    TIMEOUT 300
  )

  # Two origins' statuses to ONE recipient reach both of that recipient's
  # readers -- the application's and a master's -- held untaken while both are
  # written (the channel keeps the last pf_ServiceStatusHistoryDepth samples of
  # an instance, volatile, at every end). A real participant, through
  # tests/tools/mid_resource_face.sh's private DCPSInfoRepo on its own port.
  add_executable(pf_ServiceStatusHistory_Tests
    tests/unit/pf_ServiceStatusHistory_Tests.cpp
    pf_ServiceStatus_Writer.cpp
    pf_ServiceStatus_Listener.cpp
    pf_Child_Status_Listener.cpp
    pf_Results_Gateway.cpp
    pf_Participant.cpp
    pf_Domain.cpp
    pf_Topic.cpp
    pf_FilteredTopic.cpp
    pf_Publisher.cpp
    pf_Subscriber.cpp
    pf_Command.cpp
    pf_Commands.cpp
    pf_Results_Types.cpp
    pf_Json.cpp
    pf_Hash.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_ServiceStatusHistory_Tests Messenger.idl)
  pf_common_target_setup(pf_ServiceStatusHistory_Tests)
  target_include_directories(pf_ServiceStatusHistory_Tests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${COIN_OR_INCLUDE_DIR}
  )
  target_link_libraries(pf_ServiceStatusHistory_Tests PRIVATE ${CMAKE_DL_LIBS})
  add_test(
    NAME pf_ServiceStatusKeepsEveryOrigin
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/mid_resource_face.sh
            $<TARGET_FILE:pf_ServiceStatusHistory_Tests>
            12378
  )
  set_tests_properties(pf_ServiceStatusKeepsEveryOrigin PROPERTIES
    LABELS "unit;integration;public"
    RUN_SERIAL TRUE
    TIMEOUT 300
  )

endif()

#---------------------------------------------------------------------------
# THE TERMINAL-UNSETTLED ARM'S DECISION.
#
# pf_TerminalSettle.h is header-only and std-types-only, like pf_ColumnVerifier.h
# and pf_FailurePolicy.h, and for the same reason: the decision it
# holds is reached inside pf_DecompApp::solveRelaxedAll(), a function that cannot
# be entered without a live DDS constellation, a DIP algorithm object, a compiled
# model and two child services. A decision reachable only through all of that can
# only be checked by a lane. In a pure header, it is checked against a
# table.
#
# So this target links NOTHING: no OpenDDS, no COIN-OR, no product .cpp. It
# mirrors pf_ColumnVerifier_Tests' shape exactly.
#---------------------------------------------------------------------------
if(PF_BUILD_UNIT_TESTS)

  add_executable(pf_TerminalSettle_Tests
    tests/unit/pf_TerminalSettle_Tests.cpp
  )
  target_compile_features(pf_TerminalSettle_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_TerminalSettle_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pf_TerminalSettle COMMAND pf_TerminalSettle_Tests)
  set_tests_properties(pf_TerminalSettle PROPERTIES LABELS "unit;fast;public")

endif()

#---------------------------------------------------------------------------
# THE REGISTRATION ACKNOWLEDGEMENT.
#
# pf_RegistrationAck.h is header-only and std-types-only, like pf_TerminalSettle.h
# and pf_ColumnVerifier.h, and for a reason of its own: the
# WRITER is pf_RegService_Commands_Listener.cpp (OpenDDS, the Register service)
# and the READER is pf_conductor_supervisor, a library that is deliberately
# DDS-FREE. The one thing both must agree on -- the mark -- therefore has to live
# in a header that neither drags anything into the other.
#
# So this target links NOTHING: no OpenDDS, no COIN-OR, no product .cpp. It
# includes pf_Error.h as well, which is independent of OpenDDS by design, to pin
# kCode against pf_ErrorCodes::RegistryServiceRegistered.
#---------------------------------------------------------------------------
if(PF_BUILD_UNIT_TESTS)

  add_executable(pf_RegistrationAck_Tests
    tests/unit/pf_RegistrationAck_Tests.cpp
  )
  target_compile_features(pf_RegistrationAck_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_RegistrationAck_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pf_RegistrationAck COMMAND pf_RegistrationAck_Tests)
  set_tests_properties(pf_RegistrationAck PROPERTIES LABELS "unit;fast;public")

  # THE SHELL SIDE OF THE SAME MARK. The nine e2e runners cannot include a
  # header, so tests/e2e/lib.sh carries the one shell copy and this script test
  # pins it to pf_RegistrationAck::kMark -- and refuses any runner that spells
  # the mark for itself. No binaries and no constellation, so it takes the fast
  # tool tests' labels, exactly as pf_StagingParity does.
  add_test(
    NAME pf_RegAckMarkParity
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/regack_mark_parity.sh"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_RegAckMarkParity PROPERTIES
    LABELS "unit;fast;public"
    TIMEOUT 120)

endif()

#---------------------------------------------------------------------------
# THE THREE HARNESS MARKS.
#
# pf_HarnessMarks.h is header-only and std-types-only, like pf_RegistrationAck.h.
# Its writers are three OpenDDS translation units (App.cpp,
# pf_SubprobService_Solver_Manager.cpp, pf_ReducedCosts.cpp) and its readers are
# shell, so the header must drag nothing into either.
#
# So this target links NOTHING: no OpenDDS, no COIN-OR, no product .cpp. What a
# lane cannot prove is exactly what this pins -- the bytes of each record, and
# the price fingerprint: that fp is the vector as printed at six significant
# digits and fpx separates what fp ties.
#---------------------------------------------------------------------------
if(PF_BUILD_UNIT_TESTS)

  add_executable(pf_HarnessMarks_Tests
    tests/unit/pf_HarnessMarks_Tests.cpp
  )
  target_compile_features(pf_HarnessMarks_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_HarnessMarks_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pf_HarnessMarks COMMAND pf_HarnessMarks_Tests)
  set_tests_properties(pf_HarnessMarks PROPERTIES LABELS "unit;fast;public")

  # THE SHELL SIDE OF THE SAME THREE MARKS. The assert scripts and runners
  # cannot include a header, so tests/e2e/marks.sh carries the one shell copy of
  # each and this script test pins them to pf_HarnessMarks.h -- refuses any
  # consumer that spells a mark for itself, refuses a mark that no consumer
  # reads, and refuses any of the thirteen retired Debug_Output strings coming
  # back as a reader. No binaries and no constellation, so it takes the fast
  # tool tests' labels, exactly as pf_RegAckMarkParity does.
  add_test(
    NAME pf_HarnessMarksParity
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/harness_marks_parity.sh"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_HarnessMarksParity PROPERTIES
    LABELS "unit;fast;public"
    TIMEOUT 120)

endif()

#---------------------------------------------------------------------------
# THE ENGINE-LANE LIST IS SPELLED TWICE, SO SOMETHING MUST PIN IT.
#
# tests/tools/proof/ holds the byte-stability tooling: capture the
# 24-lane set, compare 292 extraction pairs, run the 58-row ladder, build the
# Debug_Output 0 copy. capture_all.sh sweeps the lanes named in
# tests/tools/proof/engine_lanes.txt; ctest runs the lanes named in
# PF_E2E_ENGINE_LANES above. Those are two spellings of one list.
#
# The failure mode of two spellings is silent. Add a lane to the suite and
# forget the file, and every later proof sweeps 22 lanes while the suite runs
# 23, prints pairs=292, and never compares the new
# lane. Nothing goes red; the proof just stops covering the thing it is there
# for. This test is what makes the two lists one.
#
# No binaries and no constellation -- it reads two files -- so it takes the
# fast tool tests' labels, exactly as pf_HarnessMarksParity and
# pf_RegAckMarkParity do, and stays out of the lane label.
#---------------------------------------------------------------------------
if(PF_BUILD_UNIT_TESTS)

  add_test(
    NAME pf_ProofLanesParity
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/proof/lanes_parity.sh"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_ProofLanesParity PROPERTIES
    LABELS "unit;fast;public"
    TIMEOUT 120)

  # THE CAPTURE'S ENVELOPE RULE: capture_lane.sh, copied into a scratch tree
  # beside a stand-in runner, records an empty envelope and no error for a run
  # that started no application, ENVELOPE_UNREADABLE for one that started an
  # application and left no readable document (which compare.py fails even
  # against an empty reference envelope), and the five fields of a readable one
  # (tests/tools/proof/capture_envelope_cases.sh). No binary and no
  # constellation, so the fast tool tests' labels.
  add_test(
    NAME pf_ProofCaptureFailsOnlyAnUnreadableEnvelope
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/proof/capture_envelope_cases.sh"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_ProofCaptureFailsOnlyAnUnreadableEnvelope PROPERTIES
    LABELS "unit;fast;public"
    TIMEOUT 120)

  # THE STORED REFERENCE CARRIES WHAT THE CAPTURE WRITES: every lane's
  # d7_envelope.txt under tests/fixtures/proof_reference/ holds as many fields
  # as the lane capture's own extraction writes for a document that carries
  # them all (tests/tools/proof/reference_fields.py). A reference behind its
  # capture differs from every capture in that file, so a comparison against it
  # tells nothing. It reads files and runs the one extraction, so the fast tool
  # tests' labels.
  add_test(
    NAME pf_ProofReferenceCarriesWhatTheCaptureWrites
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/proof/reference_fields.py"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_ProofReferenceCarriesWhatTheCaptureWrites PROPERTIES
    LABELS "unit;fast;public"
    TIMEOUT 120)

  # EVERY COMBINATION OF THE TEST OPTIONS CONFIGURES: the tree configured under
  # each of the sixteen combinations of PF_BUILD_UNIT_TESTS,
  # PF_BUILD_PROBLEM_INPUT_TESTS, PF_BUILD_REGDB_TESTS and PF_BUILD_TEST_TOOLS,
  # each into a scratch directory, with this build's generator and compilers
  # (tests/tools/configure_combinations.sh). A configure builds and runs
  # nothing, so the fast tool tests' labels.
  add_test(
    NAME pf_EveryTestOptionCombinationConfigures
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/configure_combinations.sh" "${CMAKE_COMMAND}"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_GENERATOR}" "${CMAKE_C_COMPILER}" "${CMAKE_CXX_COMPILER}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_EveryTestOptionCombinationConfigures PROPERTIES
    LABELS "unit;fast;public"
    TIMEOUT 600)

endif()

# The republish set, through the seam pf_RepublishSet.h. The
# source list is pf_VerbAttachment_Tests' closure (the builder and the module
# types, which bring full OpenDDS/ACE and the generated Messenger types), and
# nothing in the binary opens a participant.
if(PF_BUILD_UNIT_TESTS)
  add_executable(pf_RepublishSet_Tests
    tests/unit/pf_RepublishSet_Tests.cpp
    pf_ProblemGraph_Builder.cpp
    pf_Graph.cpp
    pf_GraphMap.cpp
    pf_Command.cpp
    pf_Commands.cpp
    pf_DataCollection_Module.cpp
    pf_PhysicalNode_Module.cpp
    pf_Rmp_Module.cpp
    pf_Subprob_Module.cpp
    pf_ResourceDrive.cpp
    pf_ZimplStaging.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_RepublishSet_Tests Messenger.idl)
  pf_common_target_setup(pf_RepublishSet_Tests)
  target_include_directories(pf_RepublishSet_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_RepublishSet_Tests PRIVATE pf_problem_input)
  add_test(NAME pf_RepublishSet COMMAND pf_RepublishSet_Tests)
  set_tests_properties(pf_RepublishSet PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_MovedBoundaryRepublishesItsFormerParent COMMAND pf_RepublishSet_Tests boundary_move)
  set_tests_properties(pf_MovedBoundaryRepublishesItsFormerParent PROPERTIES LABELS "unit;fast;public")

  # The chaos mode's parser -- absent is all zero, each fault defined, and
  # every refusal naming its token.
  add_executable(pf_Chaos_Tests tests/unit/pf_Chaos_Tests.cpp)
  target_compile_features(pf_Chaos_Tests PRIVATE cxx_std_17)
  target_link_libraries(pf_Chaos_Tests PRIVATE pf_problem_input)
  add_test(NAME pf_Chaos COMMAND pf_Chaos_Tests)
  set_tests_properties(pf_Chaos PROPERTIES LABELS "unit;fast;public")

  # The overall-problem service's front door
  # without a constellation -- the correlation a NACK carries, the handoff
  # queue from its listener to main, the guarded reconstruction, and the
  # grammar of the three `ovr` chaos knobs (pf_OverallProblem_Handoff.h).
  add_executable(pf_OverallProblemHandoff_Tests tests/unit/pf_OverallProblemHandoff_Tests.cpp)
  target_compile_features(pf_OverallProblemHandoff_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_OverallProblemHandoff_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_OverallProblemHandoff_Tests PRIVATE pf_problem_input Threads::Threads)
  add_test(NAME pf_OverallProblemHandoff COMMAND pf_OverallProblemHandoff_Tests)
  set_tests_properties(pf_OverallProblemHandoff PROPERTIES LABELS "unit;fast;public")

  # The shared-object slot -- an empty slot, a store
  # under a held copy, a retire, and a loader against a storer (also run
  # under the TSan tree).
  add_executable(pf_Shared_Tests tests/unit/pf_Shared_Tests.cpp)
  target_compile_features(pf_Shared_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_Shared_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_Shared_Tests PRIVATE Threads::Threads)
  add_test(NAME pf_Shared COMMAND pf_Shared_Tests)
  set_tests_properties(pf_Shared PROPERTIES LABELS "unit;fast;public")

  # The list a service's main frees after its participant's
  # teardown -- the reverse of the adoption order, each object once, and
  # nothing freed by a list that is unwound past instead of released.
  add_executable(pf_TeardownList_Tests tests/unit/pf_TeardownList_Tests.cpp)
  target_compile_features(pf_TeardownList_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_TeardownList_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pf_TeardownList COMMAND pf_TeardownList_Tests)
  set_tests_properties(pf_TeardownList PROPERTIES LABELS "unit;fast;public")

  # The readiness barrier's table -- an
  # early record kept, a campaign boundary dropped at the next adoption, a
  # mid's inner solves under one module, the key, and the bounded wait woken
  # from another thread.
  add_executable(pf_ReadinessTable_Tests tests/unit/pf_ReadinessTable_Tests.cpp)
  target_compile_features(pf_ReadinessTable_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ReadinessTable_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_ReadinessTable_Tests PRIVATE Threads::Threads)
  add_test(NAME pf_ReadinessTable COMMAND pf_ReadinessTable_Tests)
  set_tests_properties(pf_ReadinessTable PROPERTIES LABELS "unit;fast;public")

  # Rules of the readiness table, each a named test: a selective update keeps a
  # child ready only on a record of the module it holds; a revision without
  # digits is refused; a record without a token is kept for the fallback.
  add_executable(pf_ReadinessRules_Tests tests/unit/pf_ReadinessRules_Tests.cpp)
  target_compile_features(pf_ReadinessRules_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ReadinessRules_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_ReadinessRules_Tests PRIVATE Threads::Threads)
  foreach(pf_readiness_rule
      "pf_ReadinessRejectsOlderSubmission:older_submission"
      "pf_ReadinessRefusesRevisionWithoutDigits:revision_digits"
      "pf_ReadinessKeepsAnEarlyRecordWithoutAToken:tokenless_early")
    string(REPLACE ":" ";" pf_readiness_pair "${pf_readiness_rule}")
    list(GET pf_readiness_pair 0 pf_readiness_name)
    list(GET pf_readiness_pair 1 pf_readiness_case)
    add_test(NAME ${pf_readiness_name} COMMAND pf_ReadinessRules_Tests ${pf_readiness_case})
    set_tests_properties(${pf_readiness_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  # Rules of the staging units, each a named test: the block plan reads an MPS
  # only whole and each line on its own; the mid-interface scanner reads the
  # source as one stream; a dump unit holds one request and every input.
  add_executable(pf_StagingRules_Tests
    tests/unit/pf_StagingRules_Tests.cpp
    pf_BlockPlan.cpp
    pf_ZimplStaging.cpp
    pf_StagingDump.cpp
  )
  target_compile_features(pf_StagingRules_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_StagingRules_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_definitions(pf_StagingRules_Tests
    PRIVATE PF_STAGING_RULES_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
  foreach(pf_staging_rule
      "pf_BlockPlanRefusesTruncatedMps:truncated_mps"
      "pf_BlockPlanReadsLineByLine:line_by_line"
      "pf_MidInterfaceScannerReadsTheWholeSource:scanner"
      "pf_StagingDumpClearsEarlierUnit:dump_clears"
      "pf_StagingDumpKeepsEveryInput:dump_names")
    string(REPLACE ":" ";" pf_staging_pair "${pf_staging_rule}")
    list(GET pf_staging_pair 0 pf_staging_name)
    list(GET pf_staging_pair 1 pf_staging_case)
    add_test(NAME ${pf_staging_name} COMMAND pf_StagingRules_Tests ${pf_staging_case})
    set_tests_properties(${pf_staging_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  # Rules of the problem graph and the walk that stages it, each a named test.
  # The toolchain of pf_LocalPlacement_Tests (the builder pulls in pf_Graph and
  # the module headers), with the staging walk's two sources.
  add_executable(pf_GraphRules_Tests
    tests/unit/pf_GraphRules_Tests.cpp
    pf_ProblemGraph_Builder.cpp
    pf_ResourceDrive.cpp
    pf_ZimplStaging.cpp
    pf_StagingPlan.cpp
    pf_StagingPlan_Graph.cpp
    pf_Graph.cpp
    pf_GraphMap.cpp
    pf_Command.cpp
    pf_Commands.cpp
    pf_DataCollection_Module.cpp
    pf_PhysicalNode_Module.cpp
    pf_Rmp_Module.cpp
    pf_Subprob_Module.cpp
  )
  OPENDDS_TARGET_SOURCES(pf_GraphRules_Tests Messenger.idl)
  pf_common_target_setup(pf_GraphRules_Tests)
  target_include_directories(pf_GraphRules_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_GraphRules_Tests PRIVATE pf_problem_input)
  foreach(pf_graph_rule
      "pf_BlockOrderIsServiceRankForSharedModule:block_order"
      "pf_FailedGraphWriteIsRefused:write_failed"
      "pf_GraphScratchIsPrivateToItsProcess:private_scratch"
      "pf_EpigraphIsTheVariableDeclaration:epigraph"
      "pf_PartialQueryPlacementIsUnconnected:partial_placement"
      "pf_GraphIndexIsPerGraph:index_per_graph"
      "pf_GraphWalksDoNotShareACursor:walk_cursor"
      "pf_GraphMapRefusesARepeatedListedId:listed_ids"
      "pf_GraphReadsALoneVertexAsAVertex:lone_vertex")
    string(REPLACE ":" ";" pf_graph_pair "${pf_graph_rule}")
    list(GET pf_graph_pair 0 pf_graph_name)
    list(GET pf_graph_pair 1 pf_graph_case)
    add_test(NAME ${pf_graph_name} COMMAND pf_GraphRules_Tests ${pf_graph_case})
    set_tests_properties(${pf_graph_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()

  add_library(pf_TestForkFailure SHARED tests/unit/pf_TestForkFailure.cpp)
  target_compile_features(pf_TestForkFailure PRIVATE cxx_std_17)
  target_link_libraries(pf_TestForkFailure PRIVATE ${CMAKE_DL_LIBS})
  add_dependencies(pf_ProcessRules_Tests pf_TestForkFailure)
  add_dependencies(pf_GraphRules_Tests pf_TestForkFailure)
  add_test(NAME pf_JsonAtomicWriteNeedsBothChildren
    COMMAND ${CMAKE_COMMAND}
      "-Dpf_library=$<TARGET_FILE:pf_TestForkFailure>"
      "-Dpf_program=$<TARGET_FILE:pf_ProcessRules_Tests>"
      "-Dpf_case=json_tmp" "-Dpf_marker=FAIL  json_tmp: two processes writing one destination read a whole document every time"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_TestForkFailure.cmake")
  add_test(NAME pf_GraphScratchNeedsBothChildren
    COMMAND ${CMAKE_COMMAND}
      "-Dpf_library=$<TARGET_FILE:pf_TestForkFailure>"
      "-Dpf_program=$<TARGET_FILE:pf_GraphRules_Tests>"
      "-Dpf_case=private_scratch" "-Dpf_marker=FAIL  two processes building in one directory each read back their own graph, every time"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_TestForkFailure.cmake")
  set_tests_properties(pf_JsonAtomicWriteNeedsBothChildren pf_GraphScratchNeedsBothChildren
    PROPERTIES LABELS "unit;fast;public" TIMEOUT 90)

  # The peer-liveness set a master's DDS listeners write
  # (handle -> id learned from the samples; lost and alive marks) and its two
  # waits read each slice -- header-only and DDS-free, so the unit links
  # nothing but threads.
  # Rules of the peer-liveness set, each a named test: an older publication's
  # late loss does not mark its restarted service lost.
  add_executable(pf_LivenessRules_Tests tests/unit/pf_LivenessRules_Tests.cpp)
  target_compile_features(pf_LivenessRules_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_LivenessRules_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_LivenessRules_Tests PRIVATE Threads::Threads)
  add_test(NAME pf_LateLossOfAnOldPublicationIsIgnored COMMAND pf_LivenessRules_Tests old_publication_loss)
  set_tests_properties(pf_LateLossOfAnOldPublicationIsIgnored PROPERTIES LABELS "unit;fast;public")

  add_executable(pf_PeerLiveness_Tests tests/unit/pf_PeerLiveness_Tests.cpp)
  target_compile_features(pf_PeerLiveness_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_PeerLiveness_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_PeerLiveness_Tests PRIVATE Threads::Threads)
  add_test(NAME pf_PeerLiveness COMMAND pf_PeerLiveness_Tests)
  set_tests_properties(pf_PeerLiveness PROPERTIES LABELS "unit;fast;public")

  # What a mid priced in place of its
  # own children, on its answer -- the SUBSTITUTED option's value both ways, its
  # bound of 16 and +<n>, a value that does not parse, and the parent's kept
  # accounts (one per path, by campaign, cleared with the solve, bounded).
  add_executable(pf_SubstitutionsBelow_Tests tests/unit/pf_SubstitutionsBelow_Tests.cpp)
  target_compile_features(pf_SubstitutionsBelow_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_SubstitutionsBelow_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_SubstitutionsBelow_Tests PRIVATE Threads::Threads)
  add_test(NAME pf_SubstitutionsBelow COMMAND pf_SubstitutionsBelow_Tests)
  set_tests_properties(pf_SubstitutionsBelow PROPERTIES LABELS "unit;fast;public")

  # The reply deadline under the
  # results window -- the window unknown, the environment shorter, the
  # remaining window shorter, the margin, the 1 s floor, a clock past the
  # window, and the window attribute's reader.
  add_executable(pf_ReplyDeadline_Tests tests/unit/pf_ReplyDeadline_Tests.cpp)
  target_compile_features(pf_ReplyDeadline_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ReplyDeadline_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pf_ReplyDeadline COMMAND pf_ReplyDeadline_Tests)
  set_tests_properties(pf_ReplyDeadline PROPERTIES LABELS "unit;fast;public")
  # THE PAGES THE PROOF AND THE DEADLINES ARE DESCRIBED ON, each checked against the tree's own text.
  add_executable(pf_DeadlineOriginsAreLocal_Tests tests/unit/pf_DeadlineOriginsAreLocal_Tests.cpp)
  target_compile_features(pf_DeadlineOriginsAreLocal_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_DeadlineOriginsAreLocal_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pf_DeadlineOriginsAreLocal COMMAND pf_DeadlineOriginsAreLocal_Tests)
  add_test(NAME pf_DeadlinePagesSayLocalReserve
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_DeadlinePagesSayLocalReserve_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME pf_FarmGuideMatchesTheDesign
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_FarmGuideMatchesTheDesign_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME pf_PublicModelTrustDocs
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_PublicModelTrustDocs_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME pf_ResultsVocabularyDocs
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_ResultsVocabularyDocs_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_DeadlineOriginsAreLocal pf_DeadlinePagesSayLocalReserve pf_FarmGuideMatchesTheDesign
    pf_PublicModelTrustDocs pf_ResultsVocabularyDocs PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)
  add_test(NAME pf_RoundZeroPagesSayWhatHolds
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_RoundZeroPagesSayWhatHolds_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_RoundZeroPagesSayWhatHolds PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)

  # THE CONFIGURATION KEYS (pf_Config.h), the RTPS discovery file and the
  # peers (pf_TransportRtps.h), and the pair pre-flight's rule
  # (pf_PairPreflight.h): the defaults, PF_CONFIG's two forms, every refusal
  # by name, the retired variables, the discovery rule, the exact engine's
  # default limit by rows, the two forms of the configuration file byte for
  # byte, the 4,095-character line, a pair judged on a socket table. And the
  # parity test that holds tests/e2e/lib.sh's copy of the keys and of the
  # file, and tests/e2e/pair_preflight.py's copy of the rule, equal to them.
  add_executable(pf_Config_Tests tests/unit/pf_Config_Tests.cpp)
  target_compile_features(pf_Config_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_Config_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_Config_Tests PRIVATE Threads::Threads)
  add_test(NAME pf_Config COMMAND pf_Config_Tests)
  set_tests_properties(pf_Config PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_ConfigCommentRunsToItsLineEnd COMMAND pf_Config_Tests comment_line)
  set_tests_properties(pf_ConfigCommentRunsToItsLineEnd PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_RtpsPortsStayBelow65536 COMMAND pf_Config_Tests port_range)
  set_tests_properties(pf_RtpsPortsStayBelow65536 PROPERTIES LABELS "unit;fast;public")
  # docs/configuration/keys.md, the one table of every key, holds pf_Config.h's kinds and defaults row for row, and
  # each section it cites names the key.
  add_test(NAME pf_ConfigKeysTable
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_ConfigKeysTable_Tests.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_ConfigKeysTable PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)
  # A refusal names a known key and its reason, an item and a value by their sizes, an unknown key by name only where it
  # reads as one, and an item from a file by its line: never the refused text.
  add_executable(pf_ConfigRefusalPrivacy_Tests tests/unit/pf_ConfigRefusalPrivacy_Tests.cpp)
  target_compile_features(pf_ConfigRefusalPrivacy_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ConfigRefusalPrivacy_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_ConfigRefusalPrivacy_Tests PRIVATE Threads::Threads)
  foreach(pf_refusal_rule
          "pf_ConfigRefusalWithholdsTheRefusedText=private"
          "pf_ConfigRefusalIsBoundedByItsItem=long"
          "pf_ConfigRefusalNamesAnUnknownPfKey=neighbor"
          "pf_ConfigRefusalNamesItsFileLine=file_line")
    string(REPLACE "=" ";" pf_refusal_rule_pair "${pf_refusal_rule}")
    list(GET pf_refusal_rule_pair 0 pf_refusal_rule_name)
    list(GET pf_refusal_rule_pair 1 pf_refusal_rule_case)
    add_test(NAME ${pf_refusal_rule_name} COMMAND pf_ConfigRefusalPrivacy_Tests ${pf_refusal_rule_case})
    set_tests_properties(${pf_refusal_rule_name} PROPERTIES LABELS "unit;fast;public")
  endforeach()
  # The file inputs -- the JSON reader, the configuration file form, the pair pre-flight file -- refuse what is not a
  # regular file within its limit before reading it, one mode per process; a reader that waits on a FIFO meets the
  # timeout and fails.
  add_executable(pf_InputBoundary_Tests tests/unit/pf_InputBoundary_Tests.cpp)
  target_compile_features(pf_InputBoundary_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_InputBoundary_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_InputBoundary_Tests PRIVATE pf_problem_input Threads::Threads)
  foreach(pf_input_rule
          "pf_JsonInputReadsARegularFile=json_regular"
          "pf_JsonInputRefusesAnOversizeFile=json_oversize"
          "pf_JsonInputRefusesAFifoAtOnce=json_fifo"
          "pf_JsonInputRefusesANulName=json_nul"
          "pf_JsonInputRefusesADirectory=json_directory"
          "pf_ConfigFileRefusesAFifoAtOnce=config_fifo"
          "pf_ConfigFileRefusesAnOversizeFile=config_oversize"
          "pf_ConfigFileReadsAtItsCeiling=config_limit"
          "pf_PreflightFileRefusesAFifoAtOnce=preflight_fifo"
          "pf_PreflightFileReadsARegularFile=preflight_regular")
    string(REPLACE "=" ";" pf_input_rule_pair "${pf_input_rule}")
    list(GET pf_input_rule_pair 0 pf_input_rule_name)
    list(GET pf_input_rule_pair 1 pf_input_rule_case)
    add_test(NAME ${pf_input_rule_name} COMMAND pf_InputBoundary_Tests ${pf_input_rule_case})
    set_tests_properties(${pf_input_rule_name} PROPERTIES LABELS "unit;fast;public" TIMEOUT 10)
  endforeach()
  # The bounded reader itself on small fixtures: read whole, or refused as not regular, unopened or too large.
  add_executable(pf_BoundedInputFile_Tests tests/unit/pf_BoundedInputFile_Tests.cpp)
  target_compile_features(pf_BoundedInputFile_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_BoundedInputFile_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pf_InputFileIsReadWholeOrRefused COMMAND pf_BoundedInputFile_Tests)
  set_tests_properties(pf_InputFileIsReadWholeOrRefused PROPERTIES LABELS "unit;fast;public" TIMEOUT 10)
  # The deployment's, the launcher's, the Register's and the run's own files, and the JSON and control boundaries:
  # each claim exclusive, each refusal named, each restart the documentation allows let through.
  add_test(NAME pf_RunDirectoryClaim COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_RunArtifacts_Tests.py" "$<TARGET_FILE:pf_Conductor>" claim)
  add_test(NAME pf_RunInputNames COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_RunArtifacts_Tests.py" "$<TARGET_FILE:pf_Conductor>" input_names)
  set_tests_properties(pf_RunDirectoryClaim pf_RunInputNames PROPERTIES LABELS "unit;fast;public" TIMEOUT 45)
  add_executable(pf_SupervisorDeploymentDirectory_Tests tests/unit/pf_SupervisorDeploymentDirectory_Tests.cpp pf_Conductor_Supervisor.cpp pf_Conductor_Child.cpp pf_Conductor_DeployPlan.cpp pf_Conductor_DeployProfile.cpp)
  target_compile_features(pf_SupervisorDeploymentDirectory_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_SupervisorDeploymentDirectory_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_SupervisorDeploymentDirectory_Tests PRIVATE pf_conductor_api Threads::Threads)
  add_test(NAME pf_SupervisorDeploymentDirectory COMMAND pf_SupervisorDeploymentDirectory_Tests)
  set_tests_properties(pf_SupervisorDeploymentDirectory PROPERTIES LABELS "unit;fast;public")
  add_executable(pf_DeploymentPlacementIdentity_Tests tests/unit/pf_DeploymentPlacementIdentity_Tests.cpp pf_Conductor_Supervisor.cpp pf_Conductor_Child.cpp pf_Conductor_DeployPlan.cpp pf_Conductor_DeployProfile.cpp)
  target_compile_features(pf_DeploymentPlacementIdentity_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_DeploymentPlacementIdentity_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_DeploymentPlacementIdentity_Tests PRIVATE pf_conductor_api Threads::Threads)
  add_test(NAME pf_DeploymentPlacementIdentity COMMAND pf_DeploymentPlacementIdentity_Tests)
  set_tests_properties(pf_DeploymentPlacementIdentity PROPERTIES LABELS "unit;fast;public")
  # What a deployment's placement asks of the Register, against a registry database: its own services only, the
  # frozen one named by the liveness window.
  add_executable(pf_DeploymentSubmitsItsOwnServices_Tests tests/unit/pf_DeploymentSubmitsItsOwnServices_Tests.cpp
    pf_Conductor_Supervisor.cpp pf_Conductor_Child.cpp pf_Conductor_DeployPlan.cpp pf_Conductor_DeployProfile.cpp
    pf_RegistryQueryHandler.cpp)
  target_compile_features(pf_DeploymentSubmitsItsOwnServices_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_DeploymentSubmitsItsOwnServices_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
    ${SQLITE3_INCLUDE_DIRS})
  target_link_directories(pf_DeploymentSubmitsItsOwnServices_Tests PRIVATE ${SQLITE3_LIBRARY_DIRS})
  target_link_libraries(pf_DeploymentSubmitsItsOwnServices_Tests PRIVATE pf_conductor_api pf_problem_input
    ${SQLITE3_LIBRARIES} Threads::Threads)
  add_test(NAME pf_DeploymentSubmitsItsOwnServices COMMAND pf_DeploymentSubmitsItsOwnServices_Tests)
  set_tests_properties(pf_DeploymentSubmitsItsOwnServices PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_DeploymentFileIdentity COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_DeploymentFileIdentity_Tests.py" "$<TARGET_FILE:pf_Conductor>"
          "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/wb001")
  set_tests_properties(pf_DeploymentFileIdentity PROPERTIES LABELS "unit;fast;public" TIMEOUT 90)
  add_test(NAME pf_LaunchPathOwnership COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_LaunchPathOwnership_Tests.py" "$<TARGET_FILE:pf_Launch>")
  set_tests_properties(pf_LaunchPathOwnership PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)
  add_test(NAME pf_RegistryDirectoryOwnership COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_RegistryDirectoryOwnership_Tests.py"
          --binary "$<TARGET_FILE:pf_RegService>" --artifacts "${CMAKE_CURRENT_BINARY_DIR}/Testing/pf_RegistryDirectoryOwnership")
  set_tests_properties(pf_RegistryDirectoryOwnership PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  # A Register waits out another connection's lock on its repository while it writes its schema (its busy timeout).
  # The oracle dump's sidecar (pf_OracleDump.h): every path and column name a JSON string literal, and a file that
  # cannot be opened or written named so, with no success record.
  add_executable(pf_OracleDump_Tests tests/unit/pf_OracleDump_Tests.cpp)
  target_compile_features(pf_OracleDump_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_OracleDump_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_OracleDump_Tests PRIVATE pf_problem_input)
  add_test(NAME pf_OracleDumpSidecarIsJson COMMAND pf_OracleDump_Tests json_string)
  add_test(NAME pf_OracleDumpSidecarWrittenWholeOrNamed COMMAND pf_OracleDump_Tests sidecar_write)
  set_tests_properties(pf_OracleDumpSidecarIsJson pf_OracleDumpSidecarWrittenWholeOrNamed PROPERTIES
    LABELS "unit;fast;public" TIMEOUT 10)
  add_executable(pf_JsonPatchIndex_Tests tests/unit/pf_JsonPatchIndex_Tests.cpp)
  target_compile_features(pf_JsonPatchIndex_Tests PRIVATE cxx_std_17)
  target_link_libraries(pf_JsonPatchIndex_Tests PRIVATE pf_problem_input)
  add_test(NAME pf_JsonPatchMaximumIndexIsNotAppend COMMAND pf_JsonPatchIndex_Tests)
  set_tests_properties(pf_JsonPatchMaximumIndexIsNotAppend PROPERTIES LABELS "unit;fast;public" TIMEOUT 10)
  add_executable(pf_ControlReplyIdentity_Tests tests/unit/pf_ControlReplyIdentity_Tests.cpp)
  target_link_libraries(pf_ControlReplyIdentity_Tests PRIVATE pf_conductor_api)
  target_compile_features(pf_ControlReplyIdentity_Tests PRIVATE cxx_std_17)
  target_link_options(pf_ControlReplyIdentity_Tests PRIVATE "LINKER:--wrap=socket" "LINKER:--wrap=connect"
      "LINKER:--wrap=write" "LINKER:--wrap=read" "LINKER:--wrap=poll" "LINKER:--wrap=close")
  add_test(NAME pf_ControlReplyIdentity COMMAND pf_ControlReplyIdentity_Tests)
  set_tests_properties(pf_ControlReplyIdentity PROPERTIES LABELS "unit;fast;public" TIMEOUT 10)
  add_executable(pf_JsonOutputBoundary_Tests tests/unit/pf_JsonOutputBoundary_Tests.cpp)
  target_compile_features(pf_JsonOutputBoundary_Tests PRIVATE cxx_std_17)
  target_link_libraries(pf_JsonOutputBoundary_Tests PRIVATE pf_problem_input)
  add_test(NAME pf_JsonOutputBoundary COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/assert_json_output_boundary.py"
          --test-executable "$<TARGET_FILE:pf_JsonOutputBoundary_Tests>")
  set_tests_properties(pf_JsonOutputBoundary PROPERTIES LABELS "unit;fast;public" TIMEOUT 10)
  add_executable(pf_JsonOutputOwnership_Tests tests/unit/pf_JsonOutputOwnership_Tests.cpp)
  target_compile_features(pf_JsonOutputOwnership_Tests PRIVATE cxx_std_17)
  target_link_libraries(pf_JsonOutputOwnership_Tests PRIVATE pf_problem_input)
  add_test(NAME pf_JsonOutputOwnership COMMAND pf_JsonOutputOwnership_Tests)
  set_tests_properties(pf_JsonOutputOwnership PROPERTIES LABELS "unit;fast;public" TIMEOUT 10)
  add_test(
    NAME pf_Config_HarnessParity
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/config_parity.sh" "$<TARGET_FILE:pf_Config_Tests>"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_Config_HarnessParity PROPERTIES
    LABELS "unit;fast;public"
    TIMEOUT 120)

  # THE CORRECTNESS CONTRACT (pf_Contract.h): every rule on whatever the
  # environment says (each retired variable is set AGAINST its rule before
  # the first read), the tolerances as keys with their measured defaults and
  # their refusals, the retired variables named and not read; and, with the
  # paths of the oracle's group set, the rules that stand on them in force.
  add_executable(pf_Contract_Tests tests/unit/pf_Contract_Tests.cpp)
  target_compile_features(pf_Contract_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_Contract_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_Contract_Tests PRIVATE Threads::Threads)
  add_test(NAME pf_Contract COMMAND pf_Contract_Tests)
  set_tests_properties(pf_Contract PROPERTIES LABELS "unit;fast;public")
  # THE VOCABULARY (pf_Vocabulary.h): the one table of the results document's status, proofStatus, proof names and the
  # contract's fields, held equal to the writers (the envelope's status text, the document's proofStatus rule, the words
  # the contract's writers concatenate) and to the page, which must name every word.
  add_executable(pf_Vocabulary_Tests tests/unit/pf_Vocabulary_Tests.cpp pf_Results_Types.cpp)
  target_compile_features(pf_Vocabulary_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_Vocabulary_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_Vocabulary_Tests PRIVATE pf_problem_input Threads::Threads)
  add_test(NAME pf_Vocabulary COMMAND pf_Vocabulary_Tests "${CMAKE_CURRENT_SOURCE_DIR}/docs/configuration/correctness_contract.md")
  set_tests_properties(pf_Vocabulary PROPERTIES LABELS "unit;fast;public")
  # Rules of the contract that are one pure function each (pf_Contract.h,
  # pf_Oracle.h, pf_TestFault.h), held on that function.
  add_executable(pf_ContractRules_Tests tests/unit/pf_ContractRules_Tests.cpp)
  target_compile_features(pf_ContractRules_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_ContractRules_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_ContractRules_Tests PRIVATE Threads::Threads)
  add_test(NAME pf_SeedsCloseOnAbsoluteGap COMMAND pf_ContractRules_Tests seeds_close)
  set_tests_properties(pf_SeedsCloseOnAbsoluteGap PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_SeedsCloseOnIncumbentAndBound COMMAND pf_ContractRules_Tests incumbent_meets_bound)
  set_tests_properties(pf_SeedsCloseOnIncumbentAndBound PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_SeedsCloseReadsTheStepsTolerance COMMAND pf_ContractRules_Tests seeds_close_tol)
  set_tests_properties(pf_SeedsCloseReadsTheStepsTolerance PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_RoundZeroOffersAPointThatMeetsTheBound COMMAND pf_ContractRules_Tests round_zero_offer)
  set_tests_properties(pf_RoundZeroOffersAPointThatMeetsTheBound PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_RoundZeroLinearNeedsArmedCopyRows COMMAND pf_ContractRules_Tests round_zero_gate)
  set_tests_properties(pf_RoundZeroLinearNeedsArmedCopyRows PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_WindowProbeVouchesOnExactPrices COMMAND pf_ContractRules_Tests window_probe_verdict)
  set_tests_properties(pf_WindowProbeVouchesOnExactPrices PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_BlankTokenIsNotExact COMMAND pf_ContractRules_Tests block_term)
  set_tests_properties(pf_BlankTokenIsNotExact PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_StaleCandidateWithholdsSeedBounds COMMAND pf_ContractRules_Tests seed_bound)
  set_tests_properties(pf_StaleCandidateWithholdsSeedBounds PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_StandInBoundBeforeEitherKind COMMAND pf_ContractRules_Tests stand_in_bound)
  set_tests_properties(pf_StandInBoundBeforeEitherKind PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_CopiesBoundCarriesCondition COMMAND pf_ContractRules_Tests window_note)
  set_tests_properties(pf_CopiesBoundCarriesCondition PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_StrictPointScalesBounds COMMAND pf_ContractRules_Tests strict_point)
  set_tests_properties(pf_StrictPointScalesBounds PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_FaultTagNamesEveryHook COMMAND pf_ContractRules_Tests fault_tag)
  set_tests_properties(pf_FaultTagNamesEveryHook PROPERTIES LABELS "unit;fast;public"
    ENVIRONMENT "PF_TEST_FAULT_PAIR=1058;PF_TEST_FAULT_RESULTS=1000")
  add_test(NAME pf_CandidatePartIsThePointChecked COMMAND pf_ContractRules_Tests column_stands)
  set_tests_properties(pf_CandidatePartIsThePointChecked PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_RangedRowUsesItsViolatedSide COMMAND pf_ContractRules_Tests violated_side)
  set_tests_properties(pf_RangedRowUsesItsViolatedSide PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_ContractWordKeepsBothAssumptions COMMAND pf_ContractRules_Tests contract_both)
  set_tests_properties(pf_ContractWordKeepsBothAssumptions PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_StandInWithholdsANegativeProof COMMAND pf_ContractRules_Tests stand_in_negative)
  set_tests_properties(pf_StandInWithholdsANegativeProof PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_CertificateNeedsTrustRound COMMAND pf_ContractRules_Tests contract_word)
  set_tests_properties(pf_CertificateNeedsTrustRound PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_IntegerWordFollowsTheLiveBound COMMAND pf_ContractRules_Tests live_bound)
  set_tests_properties(pf_IntegerWordFollowsTheLiveBound PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_AtOracleNeedsRoundZeroClose COMMAND pf_ContractRules_Tests at_oracle)
  set_tests_properties(pf_AtOracleNeedsRoundZeroClose PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_HaltPrintsNoBounds COMMAND pf_ContractRules_Tests end_block)
  set_tests_properties(pf_HaltPrintsNoBounds PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_BudgetEndWithoutEvidenceIsUnknown COMMAND pf_ContractRules_Tests budget_end)
  set_tests_properties(pf_BudgetEndWithoutEvidenceIsUnknown PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_UnknownPrintsNoIncumbent COMMAND pf_ContractRules_Tests end_incumbent)
  set_tests_properties(pf_UnknownPrintsNoIncumbent PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_RefutedSolutionLimitPrintsUnknown COMMAND pf_ContractRules_Tests end_word_solution_limit)
  set_tests_properties(pf_RefutedSolutionLimitPrintsUnknown PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_PrintedBoundNeedsAnIncumbent COMMAND pf_ContractRules_Tests printed_bound)
  set_tests_properties(pf_PrintedBoundNeedsAnIncumbent PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_SolutionFileFollowsThePointCheck COMMAND pf_ContractRules_Tests solution_output)
  set_tests_properties(pf_SolutionFileFollowsThePointCheck PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_ConsoleWordCountsStandInsBelow COMMAND pf_ContractRules_Tests end_stand_in)
  set_tests_properties(pf_ConsoleWordCountsStandInsBelow PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_RecountRefusesAPointThatIsNotNumbers COMMAND pf_ContractRules_Tests recount_numbers)
  set_tests_properties(pf_RecountRefusesAPointThatIsNotNumbers PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_WindowNoteSaysWhatTheProbeDid COMMAND pf_ContractRules_Tests window_note_probe)
  set_tests_properties(pf_WindowNoteSaysWhatTheProbeDid PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_Contract_Paths COMMAND pf_Contract_Tests --paths)
  set_tests_properties(pf_Contract_Paths PROPERTIES
    LABELS "unit;fast;public"
    ENVIRONMENT "PF_CONFIG=@${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_Oracle_none.cfg;PF_TEST_FAULT_MODEL=tighten@1048")

  # THE ORACLE AND THE ENGINES (pf_Oracle.h): with nothing set the oracle is
  # on and every rule of the stack it stands on is true whatever the
  # environment says; each key takes its values through PF_CONFIG; what
  # follows the node's arm follows it; no retired variable is read.
  add_executable(pf_Oracle_Tests tests/unit/pf_Oracle_Tests.cpp)
  target_compile_features(pf_Oracle_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_Oracle_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_Oracle_Tests PRIVATE Threads::Threads)
  add_test(NAME pf_Oracle COMMAND pf_Oracle_Tests)
  set_tests_properties(pf_Oracle PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_Oracle_None COMMAND pf_Oracle_Tests --none)
  set_tests_properties(pf_Oracle_None PROPERTIES
    LABELS "unit;fast;public"
    ENVIRONMENT "PF_CONFIG=@${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_Oracle_none.cfg")
  add_test(NAME pf_Oracle_Gpu COMMAND pf_Oracle_Tests --gpu)
  set_tests_properties(pf_Oracle_Gpu PROPERTIES
    LABELS "unit;fast;public"
    ENVIRONMENT "PF_CONFIG=@${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_Oracle_gpu.cfg")

  # THE RAW CLOCK (pf_Clock.h): pf_RawClock is CLOCK_MONOTONIC_RAW as a C++
  # clock, every duration of the product is taken on it, and the rule test
  # holds that no source of the product (the root's *.cpp and *.h) and no unit
  # test that times it names std::chrono::steady_clock.
  add_executable(pf_Clock_Tests tests/unit/pf_Clock_Tests.cpp)
  target_compile_features(pf_Clock_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_Clock_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(pf_Clock_Tests PRIVATE Threads::Threads)
  add_test(NAME pf_Clock COMMAND pf_Clock_Tests)
  set_tests_properties(pf_Clock PROPERTIES LABELS "unit;fast;public")
  add_test(
    NAME pf_Clock_Rule
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/clock_rule.sh"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_Clock_Rule PROPERTIES
    LABELS "unit;fast;public"
    TIMEOUT 60)
  # THE NAMES RULE: no old name of tools/rename/rename_map.tsv, and no name carrying a retired prefix, is spelled in the
  # tree but in pf_Config.h's retired-names table and the map itself (a record an earlier run wrote under an old name is
  # read through the map: apply_map.py --translate).
  add_test(
    NAME pf_NoOldNameInTheTree
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tools/rename/apply_map.py" --root "${CMAKE_CURRENT_SOURCE_DIR}" --check
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(pf_NoOldNameInTheTree PROPERTIES
    LABELS "unit;fast;public"
    TIMEOUT 300)

  # The child's price-sample rule -- a sample of a
  # campaign the face did not adopt moves no watermark, the adopted campaign's
  # are judged by the watermark, nothing before the first adoption, the empty token,
  # and the watermark forgotten at every adoption.
  add_executable(pf_PriceWatermark_Tests tests/unit/pf_PriceWatermark_Tests.cpp)
  target_compile_features(pf_PriceWatermark_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_PriceWatermark_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pf_PriceWatermark COMMAND pf_PriceWatermark_Tests)
  set_tests_properties(pf_PriceWatermark PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_QueuedPriceKeepsItsCampaignsBoundary COMMAND pf_PriceWatermark_Tests queued_boundary)
  set_tests_properties(pf_QueuedPriceKeepsItsCampaignsBoundary PROPERTIES LABELS "unit;fast;public")
endif()

# What the warning policy does not apply to.  (1) Vendor headers are
# SYSTEM wherever a target already names them, so their diagnostics are the
# vendor's business.  (2) The opendds_idl/tao_idl outputs are compiled -w.
get_property(pf_all_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(pf_target IN LISTS pf_all_targets)
  get_target_property(pf_target_type ${pf_target} TYPE)
  if(pf_target_type STREQUAL "UTILITY" OR pf_target_type STREQUAL "INTERFACE_LIBRARY")
    continue()
  endif()
  foreach(pf_vendor_dir IN ITEMS "${COIN_OR_INCLUDE_DIR}" "${HIGHS_INCLUDE_DIR}" "${pf_zimpl_includes}")
    get_target_property(pf_target_includes ${pf_target} INCLUDE_DIRECTORIES)
    if(pf_vendor_dir AND pf_vendor_dir IN_LIST pf_target_includes)
      target_include_directories(${pf_target} SYSTEM PRIVATE "${pf_vendor_dir}")
    endif()
    get_target_property(pf_target_interface ${pf_target} INTERFACE_INCLUDE_DIRECTORIES)
    if(pf_vendor_dir AND pf_vendor_dir IN_LIST pf_target_interface)
      target_include_directories(${pf_target} SYSTEM INTERFACE "${pf_vendor_dir}")
    endif()
  endforeach()
  get_target_property(pf_target_sources ${pf_target} SOURCES)
  foreach(pf_source IN LISTS pf_target_sources)
    if(pf_source MATCHES "/opendds_generated/")
      set_source_files_properties("${pf_source}" PROPERTIES COMPILE_OPTIONS "-w")
    endif()
  endforeach()
endforeach()

# ---------------------------------------------------------------------------
# THE LANES THAT NAME A CONFIGURATION KEY (tests/e2e/README.md, "The reason beside an expectation").
#
# A lane of the campaign before the oracle tests the pricing campaign AS SUCH -- the round its fault or its command is
# aimed at, a limit that cuts pricing rounds, a claim only a pricing round makes -- so its registered run names
# pf.oracle.placement=none; the reason stands on the lane's line. (The engine lanes of run_engines.sh name the key in
# their own lane functions, `before_oracle`.) The two lanes whose fault is a leaf dead BEFORE the solve name
# pf.hosting.module_match_wait_s=0: the distribution service writes the dead leaf's module without waiting for its
# reader, so that its mid meets the missing child; with the wait at its default the submission is refused first
# (transport.module_unmatched), which is the default's own lane to test.
# ---------------------------------------------------------------------------
function(pf_lane_names_key lane key)
  if(TEST pf_e2e_${lane})
    set_property(TEST pf_e2e_${lane} APPEND PROPERTY ENVIRONMENT "PF_CONFIG=${key}")
  endif()
endfunction()
pf_lane_names_key(fi_lying_child "pf.oracle.placement=none")                # the liar is named by a pricing round's reply limit, and the round-skip follows in the rounds after
pf_lane_names_key(pricing_ceiling "pf.oracle.placement=none")               # the pricing-call ceiling ends a campaign of more rounds than it allows
pf_lane_names_key(negcost-besteffort "pf.oracle.placement=none")            # a best_effort block's closing claim is made by the pricing campaign's last round
pf_lane_names_key(midbesteffort-d3 "pf.oracle.placement=none")              # the same claim, made through a mid
pf_lane_names_key(limits-innertime "pf.oracle.placement=none")              # the inner time limit cuts a mid's inner pricing campaign
pf_lane_names_key(limits-innertime-document "pf.oracle.placement=none")     # the same limit, declared by the document
pf_lane_names_key(limits-innertime-truncated "pf.oracle.placement=none")    # the same limit, met with an incumbent in hand
pf_lane_names_key(limits-innertime-besteffort "pf.oracle.placement=none")    # the same limit, met cold, answered best_effort
pf_lane_names_key(limits-reply "pf.oracle.placement=none")                  # the sample the lane drops is a pricing round's first price
pf_lane_names_key(patch-reply-nextwait "pf.oracle.placement=none")          # the command is timed against the wait of the pricing campaign's second round
pf_lane_names_key(patch-template-engine "pf.oracle.placement=none")         # the command is timed against the pricing campaign's second round
pf_lane_names_key(command-not-acknowledged "pf.oracle.placement=none")      # the command is timed against the pricing campaign's rounds
pf_lane_names_key(pf003m_window_exhausted "pf.oracle.placement=none")       # the window is exhausted by a pricing round's wait for a price that is dropped
pf_lane_names_key(pf003m_pause_before_submit_c1_chaos_drop "pf.oracle.placement=none")   # the price the mid ignores is a pricing round's first
pf_lane_names_key(pf003m_degrade_c1_substitute "pf.hosting.module_match_wait_s=0")       # the leaf is dead before the solve: its mid must meet the missing child
pf_lane_names_key(pf003m_degrade_c1_abort "pf.hosting.module_match_wait_s=0")            # the same, under the abort policy

# ---------------------------------------------------------------------------
# EVERY REGISTERED TEST RUNS THIS BUILD'S BINARIES. The lanes' runners, and the tools the fast suite's constellation
# tests call, stage their services from PF_BUILD_DIR and fall back to <tree>/build when it is unset -- another build
# directory, whose binaries may be older than the tree. A test selected from a build directory is a test of that
# directory: ctest sets the variable to the directory it is configured in, for every test registered above.
# pf_LanesUseConfiguredBuild reads the registrations back and fails on a test without it.
# ---------------------------------------------------------------------------
if(PF_BUILD_UNIT_TESTS)
  add_test(
    NAME pf_LanesUseConfiguredBuild
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/registered_build_dir.py" "${CMAKE_BINARY_DIR}")
  set_tests_properties(pf_LanesUseConfiguredBuild PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_MonolithRespectsPrintedPrecision
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/selftest_monolith_print.py")
  set_tests_properties(pf_MonolithRespectsPrintedPrecision PROPERTIES LABELS "unit;fast;public" TIMEOUT 30)
  # The harness's own checks, each replayed on a small recorded input (tests/e2e/selftest_gate.sh).
  foreach(pf_gate_case IN ITEMS
      "pf_AsserterFailsOnTraceback:asserter_traceback"
      "pf_StatusModeNeedsAsserterVerdict:expect_asserter"
      "pf_StatusModeKeepsCommandAndTwoProblemGates:expect_gates"
      "pf_AgreeSkipNeedsHelperSkip:agree_skip"
      "pf_PerfDriverKeepsCampaignFailure:perf_driver_exit"
      "pf_LflFailsOnDriverStatus:lfl_driver"
      "pf_LflFindsAHookRecordInALongStream:lfl_fault_fired"
      "pf_LflSuiteStopsBelowTheDiskFloor:lfl_disk_floor"
      "pf_LflHoldsAnObjectiveNearAndABoundBelow:lfl_near_bound"
      "pf_LflSkipsAHostItCannotReach:lfl_unreached_host"
      "pf_HostMapsBelongToTwoHostLanes:host_maps"
      "pf_HarnessFindsItsRootWithoutGit:repo_root"
      "pf_RefusalsAreReadOnEveryStream:rejection_streams"
      "pf_TestsDoNotPassUnchecked:unchecked_passes"
      "pf_TestsDoNotDependOnTheirAccountOrBuild:account_and_build_dir"
      "pf_EveryTestRunsUnderOneLocale:one_locale"
      "pf_NoNullBranchReadsThroughItsPointer:null_branch"
      "pf_RecordsNameNoDevelopmentStep:record_texts"
      "pf_AuthoringScriptsFailWithoutTheirOutput:authoring_outputs"
      "pf_TheTreeDeclaresTheCMakeItNeeds:cmake_floors"
      "pf_ChaosAsserterReadsExitStatus:chaos_exit"
      "pf_WbAsserterFailsOnUnreadableAnswer:wb_unreadable"
      "pf_WbLogFloorKeepsErrors:wb_log_floor"
      "pf_DeepLaneNeedsOrdinaryLog:deep_log"
      "pf_AsserterReadsTheDocumentsProofWord:proof_word"
      "pf_DocumentRunnerAssertsTheProofWord:document_proof_word"
      "pf_BoundChecksTakeOnlyAValueInHand:bound_checks"
      "pf_DocumentChecksReadWhatTheyClaim:document_checks"
      "pf_RunnerKeepsTheCallersWorkdir:workdir_kept"
      "pf_SameAnswerComparesSomething:same_answer_checks"
      "pf_WbAuditNeedsItsSurvivorsFile:wb_audit_missing"
      "pf_LadderFailsOnNoWork:ladder_checks"
      "pf_EvidenceToolsDecideOnlyWhatTheyCan:evidence_tools"
      "pf_MeasuringScorerScoresTheContract:m33_scorer"
      "pf_FixtureOraclesEnumerateWhatIsDeclared:fixture_oracles"
      "pf_HarnessComparesEveryBinaryCopy:binary_copy")
    string(REPLACE ":" ";" pf_gate_pair "${pf_gate_case}")
    list(GET pf_gate_pair 0 pf_gate_name)
    list(GET pf_gate_pair 1 pf_gate_arg)
    add_test(
      NAME ${pf_gate_name}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/selftest_gate.sh" ${pf_gate_arg}
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(${pf_gate_name} PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)
  endforeach()
  add_test(NAME pf_LadderRequiresCurrentRecords
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/selftest_ladder_records.py")
  set_tests_properties(pf_LadderRequiresCurrentRecords PROPERTIES LABELS "unit;fast;public" TIMEOUT 30)
  add_executable(pf_TestKill_Tests tests/unit/pf_TestKill_Tests.cpp)
  target_compile_features(pf_TestKill_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_TestKill_Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME pf_TestKillRefusesBroadcastTarget COMMAND pf_TestKill_Tests)
  set_tests_properties(pf_TestKillRefusesBroadcastTarget PROPERTIES LABELS "unit;fast;public")
  add_test(NAME pf_ContractProofBoundGate
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/selftest_m33_contract_bound.py")
  set_tests_properties(pf_ContractProofBoundGate PROPERTIES LABELS "unit;fast;public" TIMEOUT 30)
endif()
# THE OWNERSHIP, REVISION AND OUTPUT TESTS OF THE DEPLOYMENT, THE CATALOG AND THE RUN: after every product target.
if(PF_BUILD_UNIT_TESTS)
  find_package(SQLite3 REQUIRED)
  add_library(pf_GraphWriteProbe SHARED tests/unit/pf_GraphWriteProbe.cpp)
  target_compile_features(pf_GraphWriteProbe PRIVATE cxx_std_17)
  target_link_libraries(pf_GraphWriteProbe PRIVATE ${CMAKE_DL_LIBS})
  add_test(NAME pf_UpdateGraphWriteFailsWhole
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_UpdateGraphWrite_Tests.py"
            "$<TARGET_FILE:pf_App>" "$<TARGET_FILE:pf_GraphWriteProbe>")
  set_tests_properties(pf_UpdateGraphWriteFailsWhole PROPERTIES LABELS "unit;fast;public" TIMEOUT 90)

  # pf_App answers a command line it cannot use (no arguments, a mistyped option) with its usage and exit 4.
  add_test(NAME pf_AppAnswersAWrongCommandLineWithItsUsage
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_AppUsage_Tests.py" "$<TARGET_FILE:pf_App>")
  set_tests_properties(pf_AppAnswersAWrongCommandLineWithItsUsage PROPERTIES LABELS "unit;fast;public" TIMEOUT 120)

  add_executable(pf_SnapshotOrder_Tests tests/unit/pf_SnapshotOrder_Tests.cpp pf_RuntimeTopology.cpp)
  target_compile_features(pf_SnapshotOrder_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_SnapshotOrder_Tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(pf_SnapshotOrder_Tests PRIVATE pf_problem_input Threads::Threads)
  target_link_options(pf_SnapshotOrder_Tests PRIVATE -Wl,--wrap=rename -Wl,--wrap=flock)
  add_test(NAME pf_SnapshotLockOrdersTheWriters COMMAND pf_SnapshotOrder_Tests)
  set_tests_properties(pf_SnapshotLockOrdersTheWriters PROPERTIES LABELS "unit;fast;public" TIMEOUT 20)

  add_executable(pf_RtpsStaging_Tests tests/unit/pf_RtpsStaging_Tests.cpp pf_Conductor_Supervisor.cpp pf_Conductor_Child.cpp
    pf_Conductor_DeployPlan.cpp pf_Json.cpp)
  target_compile_features(pf_RtpsStaging_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_RtpsStaging_Tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_options(pf_RtpsStaging_Tests PRIVATE -ffunction-sections -fdata-sections)
  target_link_options(pf_RtpsStaging_Tests PRIVATE -Wl,--gc-sections)
  target_link_libraries(pf_RtpsStaging_Tests PRIVATE Threads::Threads)
  add_test(NAME pf_StagedRtpsFileIsPrivate COMMAND pf_RtpsStaging_Tests)

  add_executable(pf_CatalogSearchErrors_Tests tests/unit/pf_CatalogSearchErrors_Tests.cpp pf_Catalog.cpp)
  target_include_directories(pf_CatalogSearchErrors_Tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(pf_CatalogSearchErrors_Tests PRIVATE cxx_std_17)
  target_compile_options(pf_CatalogSearchErrors_Tests PRIVATE -ffunction-sections -fdata-sections)
  target_link_options(pf_CatalogSearchErrors_Tests PRIVATE -Wl,--gc-sections -Wl,--wrap=sqlite3_prepare_v2
    -Wl,--wrap=sqlite3_step)
  target_link_libraries(pf_CatalogSearchErrors_Tests PRIVATE SQLite::SQLite3)
  add_test(NAME pf_CatalogSearchReportsReadFailure COMMAND pf_CatalogSearchErrors_Tests)

  add_executable(pf_AutoQuery_Tests tests/unit/pf_AutoQuery_Tests.cpp pf_Conductor_DeployPlan.cpp pf_Json.cpp)
  target_compile_features(pf_AutoQuery_Tests PRIVATE cxx_std_17)
  target_include_directories(pf_AutoQuery_Tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_options(pf_AutoQuery_Tests PRIVATE -ffunction-sections -fdata-sections)
  target_link_options(pf_AutoQuery_Tests PRIVATE -Wl,--gc-sections)
  target_link_libraries(pf_AutoQuery_Tests PRIVATE Threads::Threads)
  add_test(NAME pf_DiscoveredArmIsSubmitted COMMAND pf_AutoQuery_Tests)
  set_tests_properties(pf_StagedRtpsFileIsPrivate pf_CatalogSearchReportsReadFailure pf_DiscoveredArmIsSubmitted
    PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)

  foreach(pf_transport_rule "pf_ConductorRefusesARefusedRtpsGeneration=invalid_ports"
                            "pf_ConductorRefusesAnUnwrittenTransport=command_write"
                            "pf_ConductorLaunchesOnAPreparedTransport=valid")
    string(REPLACE "=" ";" pf_transport_pair "${pf_transport_rule}")
    list(GET pf_transport_pair 0 pf_transport_name)
    list(GET pf_transport_pair 1 pf_transport_case)
    add_test(NAME ${pf_transport_name}
      COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_TransportRefusal_Tests.py"
              "$<TARGET_FILE:pf_Conductor>" ${pf_transport_case})
    set_tests_properties(${pf_transport_name} PROPERTIES LABELS "unit;fast;public" TIMEOUT 45)
  endforeach()

  add_test(NAME pf_DefinitionFollowsItsSnapshot
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_RevisionArtifacts_Tests.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CXX_COMPILER}")
  add_executable(pf_RevisionArtifactLock_Tests tests/unit/pf_RevisionArtifactLock_Tests.cpp)
  target_include_directories(pf_RevisionArtifactLock_Tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(pf_RevisionArtifactLock_Tests PRIVATE cxx_std_17)
  set_target_properties(pf_RevisionArtifactLock_Tests PROPERTIES CXX_EXTENSIONS OFF)
  add_test(NAME pf_RevisionLockSurvivesItsHoldersCrash
    COMMAND pf_RevisionArtifactLock_Tests "${CMAKE_CURRENT_BINARY_DIR}/pf_lock_snapshot.json")
  add_test(NAME pf_CarriedScopeIsMet
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/pf_CarriedScope_Tests.py"
            --source "${CMAKE_CURRENT_SOURCE_DIR}/pf_OpService_OverallProblem_Listener.cpp" --cxx "${CMAKE_CXX_COMPILER}")
  set_tests_properties(pf_DefinitionFollowsItsSnapshot pf_RevisionLockSurvivesItsHoldersCrash pf_CarriedScopeIsMet
    PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)
  # A writer waits for another writer's lock on a snapshot a bounded time, then refuses naming the lock and its holder.
  add_test(NAME pf_SnapshotLockWaitIsBounded
    COMMAND pf_RevisionArtifactLock_Tests "${CMAKE_CURRENT_BINARY_DIR}/pf_lock_snapshot_bounded.json" bounded)
  set_tests_properties(pf_SnapshotLockWaitIsBounded PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)

  add_subdirectory(tests/persistence)
endif()

# THE CATALOG EXPORT'S AND THE LAUNCHER FRAME'S BOUNDARIES, each through the product's own processes.
if(PF_BUILD_UNIT_TESTS)
  add_test(NAME pf_CatalogExportStaysInItsDirectory
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/assert_catalog_export_paths.py"
            --pf "$<TARGET_FILE:pf>" --conductor "$<TARGET_FILE:pf_Conductor>")
  add_test(NAME pf_CatalogExportKeepsThePriorFile
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/assert_catalog_export_write_failure.py"
            --pf "$<TARGET_FILE:pf>" --conductor "$<TARGET_FILE:pf_Conductor>")
  set_tests_properties(pf_CatalogExportStaysInItsDirectory pf_CatalogExportKeepsThePriorFile
    PROPERTIES LABELS "unit;fast;public" TIMEOUT 90)
  set_tests_properties(pf_CatalogExportKeepsThePriorFile PROPERTIES SKIP_RETURN_CODE 77)
  foreach(pf_frame_case incomplete_header incomplete_body oversize bad_type valid split_valid)
    add_test(NAME pf_LaunchFrameIsBounded_${pf_frame_case}
      COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/pf_LaunchFrame_Negative.py"
              --launcher "$<TARGET_FILE:pf_Launch>" --case ${pf_frame_case})
    set_tests_properties(pf_LaunchFrameIsBounded_${pf_frame_case} PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)
  endforeach()
endif()

get_property(pf_registered_tests DIRECTORY PROPERTY TESTS)
# THE TEST SUITE NEEDS CMAKE 3.22. Its registrations set ENVIRONMENT_MODIFICATION below, which an older CMake takes
# without applying, so a fast test would read the shell's host maps; the product's own build needs 3.16.
# pf_TheTreeDeclaresTheCMakeItNeeds reads this back.
if(pf_registered_tests AND CMAKE_VERSION VERSION_LESS 3.22)
  message(FATAL_ERROR "the registered tests need CMake 3.22 (ENVIRONMENT_MODIFICATION); this is ${CMAKE_VERSION}")
endif()
foreach(pf_registered_test IN LISTS pf_registered_tests)
  set_property(TEST ${pf_registered_test} APPEND PROPERTY ENVIRONMENT "PF_BUILD_DIR=${CMAKE_BINARY_DIR}")
  # THE bh2u TESTS CARRY THE LABEL bh2u_red, which their block's note names: -L bh2u_red selects them, -LE leaves them.
  if(pf_registered_test MATCHES "^bh2u_")
    set_property(TEST ${pf_registered_test} APPEND PROPERTY LABELS "bh2u_red")
  endif()
  # ONE LOCALE FOR EVERY TEST. The harness parses its records with ASCII letter ranges, which a locale changes (a
  # Turkish one leaves i out of [a-z]), and reads tools' own words (cmp's); every registered test runs under C.UTF-8
  # whatever the shell around ctest carries. pf_EveryTestRunsUnderOneLocale reads the registrations back.
  set_property(TEST ${pf_registered_test} APPEND PROPERTY ENVIRONMENT "LC_ALL=C.UTF-8")
  # THE HOST MAPS BELONG TO THE LANES REGISTERED FOR TWO HOSTS. A test of the fast suite runs on this host whatever the
  # shell around ctest carries: neither the product's placement (PF_E2E_LFL_HOST_MAP) nor the harness's reach
  # (PF_E2E_HOST_MAP) reaches it. pf_HostMapsBelongToTwoHostLanes reads the registrations back.
  get_property(pf_registered_labels TEST ${pf_registered_test} PROPERTY LABELS)
  if(NOT "lane" IN_LIST pf_registered_labels)
    set_property(TEST ${pf_registered_test} APPEND PROPERTY ENVIRONMENT_MODIFICATION
      "PF_E2E_HOST_MAP=unset:" "PF_E2E_LFL_HOST_MAP=unset:")
  endif()
endforeach()
