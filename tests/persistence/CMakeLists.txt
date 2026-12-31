#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
# THE CATALOG'S AND THE RUNTIME TOPOLOGY'S PERSISTENCE. Each test links the library that owns the product source it
# exercises -- found among the tree's targets, so no test builds its own copy of a product file -- and a preloaded fault
# library stands in for SQLite where a migration must fail half-way. Added after every product target.
get_filename_component(pf_PersistenceRoot "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)

function(pf_PersistenceOwners pf_Directory pf_Source pf_Executable pf_Output)
    get_property(pf_Targets DIRECTORY "${pf_Directory}" PROPERTY BUILDSYSTEM_TARGETS)
    set(pf_Found "")
    foreach(pf_Target IN LISTS pf_Targets)
        get_target_property(pf_Type "${pf_Target}" TYPE)
        if((pf_Executable AND pf_Type STREQUAL "EXECUTABLE") OR
           (NOT pf_Executable AND (pf_Type STREQUAL "STATIC_LIBRARY" OR pf_Type STREQUAL "OBJECT_LIBRARY")))
            get_target_property(pf_Sources "${pf_Target}" SOURCES)
            foreach(pf_SourcePath IN LISTS pf_Sources)
                get_filename_component(pf_Name "${pf_SourcePath}" NAME)
                if(pf_Name STREQUAL pf_Source)
                    list(APPEND pf_Found "${pf_Target}")
                endif()
            endforeach()
        endif()
    endforeach()
    get_property(pf_Subdirectories DIRECTORY "${pf_Directory}" PROPERTY SUBDIRECTORIES)
    foreach(pf_Subdirectory IN LISTS pf_Subdirectories)
        pf_PersistenceOwners("${pf_Subdirectory}" "${pf_Source}" "${pf_Executable}" pf_Children)
        list(APPEND pf_Found ${pf_Children})
    endforeach()
    list(REMOVE_DUPLICATES pf_Found)
    set("${pf_Output}" "${pf_Found}" PARENT_SCOPE)
endfunction()

function(pf_PersistenceOwner pf_Source pf_Executable pf_Output)
    pf_PersistenceOwners("${pf_PersistenceRoot}" "${pf_Source}" "${pf_Executable}" pf_Owners)
    list(LENGTH pf_Owners pf_Count)
    if(NOT pf_Count EQUAL 1)
        message(FATAL_ERROR "Expected one production owner of ${pf_Source}; found: ${pf_Owners}")
    endif()
    list(GET pf_Owners 0 pf_Owner)
    set("${pf_Output}" "${pf_Owner}" PARENT_SCOPE)
endfunction()

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "The persistence fault and scheduling tests require Linux")
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(SQLite3 REQUIRED)
pf_PersistenceOwner("pf_Catalog.cpp" FALSE pf_CatalogLibrary)
pf_PersistenceOwner("pf_Json.cpp" FALSE pf_JsonLibrary)
pf_PersistenceOwner("pf_RuntimeTopology.cpp" FALSE pf_TopologyLibrary)
pf_PersistenceOwner("pf_CatalogTool.cpp" TRUE pf_CatalogToolTarget)

function(pf_PersistenceExecutable pf_Target pf_Source pf_Library)
    add_executable("${pf_Target}" "${pf_PersistenceRoot}/${pf_Source}")
    target_compile_features("${pf_Target}" PRIVATE cxx_std_17)
    target_include_directories("${pf_Target}" PRIVATE "${pf_PersistenceRoot}")
    target_link_libraries("${pf_Target}" PRIVATE "${pf_Library}")
endfunction()

pf_PersistenceExecutable(pf_CatalogPersistence_Tests tests/persistence/pf_Catalog_Persistence_Tests.cpp "${pf_CatalogLibrary}")
target_link_libraries(pf_CatalogPersistence_Tests PRIVATE SQLite::SQLite3)
foreach(pf_Rule "pf_CatalogRevisionIsImmutable=immutability" "pf_CatalogWriteChecksItsOwner=ownership"
                "pf_CatalogOrdinalAcknowledgesOnlyItsEnvelope=events")
    string(REPLACE "=" ";" pf_Pair "${pf_Rule}")
    list(GET pf_Pair 0 pf_Name)
    list(GET pf_Pair 1 pf_Mode)
    add_test(NAME ${pf_Name} COMMAND pf_CatalogPersistence_Tests "${pf_Mode}" "${CMAKE_CURRENT_BINARY_DIR}/${pf_Mode}.sqlite")
    set_tests_properties(${pf_Name} PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)
endforeach()

pf_PersistenceExecutable(pf_CatalogSnapshot_Tests tests/persistence/pf_CatalogSnapshot_Tests.cpp "${pf_CatalogLibrary}")
target_link_libraries(pf_CatalogSnapshot_Tests PRIVATE SQLite::SQLite3)
target_link_options(pf_CatalogSnapshot_Tests PRIVATE "-Wl,--wrap=sqlite3_step")
foreach(pf_Rule "pf_CatalogListReadsOneSnapshot=list" "pf_CatalogSearchReadsOneSnapshot=search")
    string(REPLACE "=" ";" pf_Pair "${pf_Rule}")
    list(GET pf_Pair 0 pf_Name)
    list(GET pf_Pair 1 pf_Mode)
    add_test(NAME ${pf_Name} COMMAND pf_CatalogSnapshot_Tests "${pf_Mode}" "${CMAKE_CURRENT_BINARY_DIR}/snapshot_${pf_Mode}.sqlite")
    set_tests_properties(${pf_Name} PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)
endforeach()

pf_PersistenceExecutable(pf_JsonClose_Tests tests/persistence/pf_JsonClose_Tests.cpp "${pf_JsonLibrary}")
target_link_libraries(pf_JsonClose_Tests PRIVATE ${CMAKE_DL_LIBS})
add_test(NAME pf_JsonCloseFailureKeepsThePriorFile COMMAND pf_JsonClose_Tests "${CMAKE_CURRENT_BINARY_DIR}/close.json")

foreach(pf_Rule "pf_TopologySnapshotWritersAreOrdered=ConcurrentWrite" "pf_RefusedSnapshotReadIsNotOverwritten=RefusedRead"
                "pf_RuntimeTopologyRevisionIsRequired=RevisionPresence")
    string(REPLACE "=" ";" pf_Pair "${pf_Rule}")
    list(GET pf_Pair 0 pf_Name)
    list(GET pf_Pair 1 pf_Case)
    pf_PersistenceExecutable("pf_RuntimeTopology_${pf_Case}_Tests"
        "tests/unit/pf_RuntimeTopology_${pf_Case}_Tests.cpp" "${pf_TopologyLibrary}")
    add_test(NAME ${pf_Name} COMMAND "pf_RuntimeTopology_${pf_Case}_Tests")
endforeach()
target_link_options(pf_RuntimeTopology_ConcurrentWrite_Tests PRIVATE "-Wl,--wrap=rename" "-Wl,--wrap=flock")

pf_PersistenceExecutable(pf_ProfileTypes_Tests tests/unit/pf_DeployProfile_PersistedTypes_Tests.cpp "${pf_JsonLibrary}")
target_sources(pf_ProfileTypes_Tests PRIVATE "${pf_PersistenceRoot}/pf_Conductor_DeployProfile.cpp")
add_test(NAME pf_SavedProfileFieldIsTypeChecked COMMAND pf_ProfileTypes_Tests)

add_library(pf_CatalogMigrationFault SHARED pf_CatalogMigrationFault.cpp)
target_compile_features(pf_CatalogMigrationFault PRIVATE cxx_std_17)
target_link_libraries(pf_CatalogMigrationFault PRIVATE SQLite::SQLite3 ${CMAKE_DL_LIBS})
add_test(NAME pf_FutureCatalogSchemaIsRefused
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/pf_CatalogSchemaVersion_Tests.py"
        --tool "$<TARGET_FILE:${pf_CatalogToolTarget}>")
add_test(NAME pf_EarlierCatalogOpens
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/pf_CatalogEarlierSchema_Tests.py"
        --tool "$<TARGET_FILE:${pf_CatalogToolTarget}>")
add_test(NAME pf_FailedMigrationLeavesTheCatalog
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/pf_CatalogMigration_Tests.py"
        --tool "$<TARGET_FILE:${pf_CatalogToolTarget}>"
        --fault-library "$<TARGET_FILE:pf_CatalogMigrationFault>")
set_tests_properties(pf_JsonCloseFailureKeepsThePriorFile pf_TopologySnapshotWritersAreOrdered pf_RuntimeTopologyRevisionIsRequired
    pf_RefusedSnapshotReadIsNotOverwritten pf_SavedProfileFieldIsTypeChecked pf_FutureCatalogSchemaIsRefused
    pf_FailedMigrationLeavesTheCatalog pf_EarlierCatalogOpens PROPERTIES LABELS "unit;fast;public" TIMEOUT 60)

# every test here runs the binaries of this build, as every test of the tree does, and reads no host map from the shell
# around ctest (the host maps belong to the lanes registered for two hosts; the top-level list says why)
get_property(pf_persistence_tests DIRECTORY PROPERTY TESTS)
foreach(pf_persistence_test IN LISTS pf_persistence_tests)
  set_property(TEST ${pf_persistence_test} APPEND PROPERTY ENVIRONMENT "PF_BUILD_DIR=${CMAKE_BINARY_DIR}")
  set_property(TEST ${pf_persistence_test} APPEND PROPERTY ENVIRONMENT "LC_ALL=C.UTF-8")
  set_property(TEST ${pf_persistence_test} APPEND PROPERTY ENVIRONMENT_MODIFICATION
    "PF_E2E_HOST_MAP=unset:" "PF_E2E_LFL_HOST_MAP=unset:")
endforeach()
