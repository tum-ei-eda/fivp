# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Chair of EDA, Technical University of Munich

# Run with cmake -P tests/test_rtl_sources.cmake. Requires real Bender >= 0.32.1
# and Git; all manifests, source views and expected failures are disposable.
cmake_minimum_required(VERSION 3.24)
include("${CMAKE_CURRENT_LIST_DIR}/../cmake/FivpRtlSources.cmake")

function(expect_equal actual expected context)
    if(NOT "${actual}" STREQUAL "${expected}")
        message(FATAL_ERROR "${context}: expected '${expected}', got '${actual}'")
    endif()
endfunction()

function(run_checked)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE _result
        OUTPUT_VARIABLE _output ERROR_VARIABLE _error)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "Fixture command failed: ${ARGN}\n${_output}${_error}")
    endif()
endfunction()

if(TEST_ACTION)
    set(PROJECT_BINARY_DIR "${TEST_ROOT}/build with spaces")
    if(TEST_ACTION STREQUAL "package")
        fivp_bender_sources(rtl ROOT "${TEST_ROOT}/graph" PACKAGE selected TARGETS rtl)
        expect_equal("${rtl_SRCS}" "${TEST_ROOT}/selected/selected.sv"
            "Package selection excludes its dependencies and the root package")
        return()
    endif()
    if(TEST_ACTION STREQUAL "manifest" OR TEST_ACTION STREQUAL "bad-patch" OR
       TEST_ACTION STREQUAL "skipped-patch")
        if(TEST_ACTION STREQUAL "bad-patch")
            set(_patch "${TEST_ROOT}/bad.patch")
        elseif(TEST_ACTION STREQUAL "skipped-patch")
            set(_patch "${TEST_ROOT}/skipped.patch")
        else()
            set(_patch "${TEST_ROOT}/manifest.patch")
        endif()
        file(SHA256 "${TEST_ROOT}/upstream/Bender.yml" _before)
        fivp_bender_manifest(test "${TEST_ROOT}/upstream" PATCH "${_patch}" OUTPUT _root)
        file(SHA256 "${TEST_ROOT}/upstream/Bender.yml" _after)
        expect_equal("${_before}" "${_after}" "Raw manifest remained unchanged")
        foreach(_excluded Bender.lock Bender.local .git .bender)
            if(EXISTS "${_root}/${_excluded}")
                message(FATAL_ERROR "Source view leaked ${_excluded}")
            endif()
        endforeach()
        if(NOT IS_SYMLINK "${_root}/src" OR NOT IS_SYMLINK "${_root}/.hidden")
            message(FATAL_ERROR "Source view did not link upstream children")
        endif()
        fivp_bender_sources(rtl ROOT "${_root}" TARGETS rtl)
        expect_equal("${rtl_SRCS}" "${TEST_ROOT}/upstream/src/view.sv" "View source path")
        if(NOT "+define+PATCHED=1" IN_LIST rtl_DEFINES)
            message(FATAL_ERROR "Patched manifest define was not imported")
        endif()
        return()
    endif()

    set(_args ROOT "${TEST_ROOT}/sources" TARGETS rtl ENV "FIVP_SOURCE_ROOT=${TEST_ROOT}/sources")
    if(TEST_ACTION STREQUAL "exclude")
        list(APPEND _args EXCLUDE_FILES "${TEST_ROOT}/sources/nested/../second.sv")
    elseif(TEST_ACTION STREQUAL "keep")
        list(APPEND _args KEEP_FILES "${TEST_ROOT}/sources/third.sv" "${TEST_ROOT}/sources/first.sv")
    elseif(TEST_ACTION STREQUAL "unknown-filter")
        list(APPEND _args EXCLUDE_FILES "${TEST_ROOT}/sources/unused.sv")
    elseif(TEST_ACTION STREQUAL "duplicate-filter")
        list(APPEND _args EXCLUDE_FILES "${TEST_ROOT}/sources/first.sv")
    elseif(TEST_ACTION STREQUAL "bad-json" OR TEST_ACTION STREQUAL "bad-shape" OR
           TEST_ACTION STREQUAL "fake-missing" OR TEST_ACTION STREQUAL "lock-change")
        set(FIVP_BENDER_EXECUTABLE "${TEST_ROOT}/fake-bender")
        list(APPEND _args ENV "FIVP_FAKE_MODE=${TEST_ACTION}")
    endif()
    fivp_bender_sources(rtl ${_args})
    if(TEST_ACTION STREQUAL "normal")
        expect_equal("${rtl_SRCS}"
            "${TEST_ROOT}/sources/first.sv;${TEST_ROOT}/sources/second.sv;${TEST_ROOT}/sources/third.sv"
            "Source ordering and target selection")
        expect_equal("${rtl_INCLUDE_DIRS}" "${TEST_ROOT}/sources/include;${TEST_ROOT}/sources/nested"
            "Inherited include directories")
        foreach(_define "+define+FLAG" "+define+NUMBER=0" "+define+EMPTY="
                "+define+TEXT=with space" "+define+TARGET_RTL")
            if(NOT _define IN_LIST rtl_DEFINES)
                message(FATAL_ERROR "Missing expected definition: ${_define}; got ${rtl_DEFINES}")
            endif()
        endforeach()
        if("+define+SIM_ONLY" IN_LIST rtl_DEFINES)
            message(FATAL_ERROR "A target-excluded group leaked its defines")
        endif()
    elseif(TEST_ACTION STREQUAL "exclude" OR TEST_ACTION STREQUAL "keep")
        expect_equal("${rtl_SRCS}" "${TEST_ROOT}/sources/first.sv;${TEST_ROOT}/sources/third.sv"
            "Exact filtering preserves manifest order")
        expect_equal("${rtl_INCLUDE_DIRS}" "${TEST_ROOT}/sources/include"
            "Excluded groups do not contribute includes")
        if("+define+NESTED_ONLY" IN_LIST rtl_DEFINES)
            message(FATAL_ERROR "An excluded group leaked its defines")
        endif()
    endif()
    return()
endif()

find_program(FIVP_BENDER_EXECUTABLE bender REQUIRED)
find_package(Git REQUIRED)
if(NOT TEST_ROOT)
    set(TEST_ROOT "${CMAKE_CURRENT_BINARY_DIR}/rtl-source-tests")
endif()
string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef _run)
get_filename_component(TEST_ROOT "${TEST_ROOT}/run-${_run}" ABSOLUTE)
file(MAKE_DIRECTORY "${TEST_ROOT}/sources/include" "${TEST_ROOT}/sources/nested"
    "${TEST_ROOT}/sources/sim")
foreach(_file first second third unused)
    file(WRITE "${TEST_ROOT}/sources/${_file}.sv" "module ${_file}; endmodule\n")
endforeach()
set(_manifest [=[package:
  name: rtl_source_test
sources:
  include_dirs: [include]
  defines:
    FLAG:
    NUMBER: "0"
    EMPTY: ""
    TEXT: "with space"
  files:
    - ${FIVP_SOURCE_ROOT}/first.sv
    - target: rtl
      include_dirs: [nested]
      defines:
        NESTED_ONLY:
      files: [second.sv]
    - target: simulation
      include_dirs: [sim]
      defines:
        SIM_ONLY:
      files: [missing-testbench.sv]
    - third.sv
]=])
file(WRITE "${TEST_ROOT}/sources/Bender.yml" "${_manifest}")

function(run_case action expected diagnostic)
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DTEST_ROOT=${TEST_ROOT}"
        "-DTEST_ACTION=${action}" "-DFIVP_BENDER_EXECUTABLE=${FIVP_BENDER_EXECUTABLE}"
        -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE _result OUTPUT_VARIABLE _output ERROR_VARIABLE _error TIMEOUT 30)
    if(expected STREQUAL "pass")
        if(NOT _result EQUAL 0)
            message(FATAL_ERROR "${action} failed:\n${_output}${_error}")
        endif()
    elseif(_result EQUAL 0 OR NOT "${_output}${_error}" MATCHES "${diagnostic}")
        message(FATAL_ERROR "${action}: expected failure '${diagnostic}', got ${_result}:\n${_output}${_error}")
    endif()
endfunction()

run_case(normal pass "")
run_case(exclude pass "")
run_case(keep pass "")
foreach(_package graph selected unselected)
    file(MAKE_DIRECTORY "${TEST_ROOT}/${_package}")
    file(WRITE "${TEST_ROOT}/${_package}/${_package}.sv" "module ${_package}; endmodule\n")
endforeach()
file(WRITE "${TEST_ROOT}/graph/Bender.yml"
    "package:\n  name: graph\ndependencies:\n  selected: {path: ../selected}\nsources: [graph.sv]\n")
file(WRITE "${TEST_ROOT}/selected/Bender.yml"
    "package:\n  name: selected\ndependencies:\n  unselected: {path: ../unselected}\nsources: [selected.sv]\n")
file(WRITE "${TEST_ROOT}/unselected/Bender.yml"
    "package:\n  name: unselected\nsources: [unselected.sv]\n")
run_case(package pass "")
run_case(unknown-filter fail "filter must match exactly once")
string(REPLACE "NESTED_ONLY:" "NUMBER: \"1\"\n        NESTED_ONLY:" _conflict "${_manifest}")
file(WRITE "${TEST_ROOT}/sources/Bender.yml" "${_conflict}")
run_case(conflict fail "Conflicting Bender define NUMBER")
run_case(exclude pass "")
string(REPLACE "NESTED_ONLY:" "FLAG: \"\"\n        NESTED_ONLY:" _conflict "${_manifest}")
file(WRITE "${TEST_ROOT}/sources/Bender.yml" "${_conflict}")
run_case(conflict fail "Conflicting Bender define FLAG")
string(REPLACE "third.sv" "first.sv" _duplicate "${_manifest}")
file(WRITE "${TEST_ROOT}/sources/Bender.yml" "${_duplicate}")
run_case(duplicate-filter fail "found 2")
file(WRITE "${TEST_ROOT}/sources/Bender.yml" "package:\n  name: empty\nsources: []\n")
run_case(empty fail "selected no RTL sources")
file(WRITE "${TEST_ROOT}/sources/Bender.yml" "package:\n  name: missing\nsources: [missing.sv]\n")
run_case(missing fail "Bender source generation failed")
file(WRITE "${TEST_ROOT}/sources/Bender.yml" "${_manifest}")

# Invalid protocol responses and a changing lock cannot be produced by a valid
# real-Bender invocation; a tiny executable exercises those error boundaries.
set(_fake [=[#!/bin/sh
if [ "$1" = "--version" ]; then
  echo 'bender 0.32.1'
  exit 0
fi
case "$FIVP_FAKE_MODE" in
  bad-json) echo '{broken' ;;
  bad-shape) echo '{}' ;;
  lock-change) echo changed >> "$2/Bender.lock"; echo '[]' ;;
  fake-missing) printf '[{"files":["%s/missing.sv"],"include_dirs":[],"defines":{}}]\n' "$2" ;;
esac
]=])
file(WRITE "${TEST_ROOT}/fake-bender" "${_fake}")
file(CHMOD "${TEST_ROOT}/fake-bender" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
run_case(bad-json fail "Invalid Bender sources JSON")
run_case(bad-shape fail "expected a flattened array")
run_case(fake-missing fail "Bender source file is missing")
run_case(lock-change fail "Bender.lock changed")

file(MAKE_DIRECTORY "${TEST_ROOT}/upstream/src" "${TEST_ROOT}/upstream/.git"
    "${TEST_ROOT}/upstream/.bender")
file(WRITE "${TEST_ROOT}/upstream/src/view.sv" "module view; endmodule\n")
file(WRITE "${TEST_ROOT}/upstream/.hidden" "hidden source metadata\n")
file(WRITE "${TEST_ROOT}/upstream/Bender.lock" "raw lock sentinel\n")
file(WRITE "${TEST_ROOT}/upstream/Bender.local" "raw local sentinel\n")
file(WRITE "${TEST_ROOT}/upstream/Bender.yml"
    "package:\n  name: source_view\ndependencies:\n  unavailable: {path: missing-dependency}\nsources:\n  files: [src/view.sv]\n")
file(WRITE "${TEST_ROOT}/manifest.patch" [=[diff --git a/Bender.yml b/Bender.yml
--- a/Bender.yml
+++ b/Bender.yml
@@ -1,6 +1,6 @@
 package:
   name: source_view
-dependencies:
-  unavailable: {path: missing-dependency}
 sources:
+  defines:
+    PATCHED: "1"
   files: [src/view.sv]
]=])
file(WRITE "${TEST_ROOT}/bad.patch" "not a patch\n")
file(WRITE "${TEST_ROOT}/skipped.patch" [=[diff --git a/other.txt b/other.txt
--- a/other.txt
+++ b/other.txt
@@ -1 +1 @@
-before
+after
]=])
run_case(manifest pass "")
run_case(manifest pass "")
run_case(bad-patch fail "Bender manifest patch does not apply")
run_case(skipped-patch fail "patch did not change Bender.yml")

# A real build must regenerate the source inventory after a manifest edit.
file(MAKE_DIRECTORY "${TEST_ROOT}/regenerate")
file(WRITE "${TEST_ROOT}/regenerate/one.sv" "module one; endmodule\n")
file(WRITE "${TEST_ROOT}/regenerate/two.sv" "module two; endmodule\n")
file(WRITE "${TEST_ROOT}/regenerate/Bender.yml" "package:\n  name: regeneration\nsources: [one.sv]\n")
set(_helper "${CMAKE_CURRENT_LIST_DIR}/../cmake/FivpRtlSources.cmake")
set(_project [=[cmake_minimum_required(VERSION 3.24)
project(rtl_regeneration NONE)
include("@_helper@")
fivp_bender_manifest(regeneration "${CMAKE_CURRENT_SOURCE_DIR}" OUTPUT manifest_root)
fivp_bender_sources(rtl ROOT "${manifest_root}" TARGETS rtl)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/inventory.txt" "${rtl_SRCS}")
add_custom_target(check_inventory ALL)
]=])
string(CONFIGURE "${_project}" _project @ONLY)
file(WRITE "${TEST_ROOT}/regenerate/CMakeLists.txt" "${_project}")
run_checked("${CMAKE_COMMAND}" -S "${TEST_ROOT}/regenerate" -B "${TEST_ROOT}/regenerate-build"
    "-DFIVP_BENDER_EXECUTABLE=${FIVP_BENDER_EXECUTABLE}")
run_checked("${CMAKE_COMMAND}" -E sleep 1)
file(WRITE "${TEST_ROOT}/regenerate/Bender.yml"
    "package:\n  name: regeneration\nsources: [one.sv, two.sv]\n")
run_checked("${CMAKE_COMMAND}" --build "${TEST_ROOT}/regenerate-build")
file(READ "${TEST_ROOT}/regenerate-build/inventory.txt" _inventory)
expect_equal("${_inventory}" "${TEST_ROOT}/regenerate/one.sv;${TEST_ROOT}/regenerate/two.sv"
    "Build regenerated sources after manifest edit")
file(TIMESTAMP "${TEST_ROOT}/regenerate-build/inventory.txt" _first_timestamp "%s")
run_checked("${CMAKE_COMMAND}" -E sleep 1)
run_checked("${CMAKE_COMMAND}" --build "${TEST_ROOT}/regenerate-build")
file(TIMESTAMP "${TEST_ROOT}/regenerate-build/inventory.txt" _second_timestamp "%s")
expect_equal("${_second_timestamp}" "${_first_timestamp}" "Unchanged second build does not reconfigure")
message(STATUS "Bender RTL source tests passed: ${TEST_ROOT}")
