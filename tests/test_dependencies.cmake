# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Chair of EDA, Technical University of Munich

# Run directly with: cmake -P tests/test_dependencies.cmake
# Only CMake, Git, Ninja or Make, and a POSIX shell are needed. Expected failures
# run in child processes; repositories, patches and fake Bender outputs are disposable.
cmake_minimum_required(VERSION 3.19)

function(expect_equal actual expected context)
    if(NOT "${actual}" STREQUAL "${expected}")
        message(FATAL_ERROR "${context}: expected '${expected}', got '${actual}'")
    endif()
endfunction()

function(expect_file path expected)
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "Expected file does not exist: ${path}")
    endif()
    file(READ "${path}" actual)
    expect_equal("${actual}" "${expected}" "Contents of ${path}")
endfunction()

function(run_checked)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE result
        OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Fixture command failed (${result}): ${ARGN}\n${output}${error}")
    endif()
    set(command_output "${output}" PARENT_SCOPE)
endfunction()

if(FIVP_TEST_CHILD)
    set(PROJECT_BINARY_DIR "${TEST_ROOT}/build with spaces")
    include("${CMAKE_CURRENT_LIST_DIR}/../cmake/FivpDependencies.cmake")
    if(FIVP_TEST_ACTION STREQUAL "path")
        # Old CMake cache values must not override the current Bender checkout.
        set(FIVP_ETISS_SOURCE_DIR "${TEST_ROOT}/stale source" CACHE PATH "" FORCE)
        if(DEFINED TEST_SCOPE)
            fivp_dependency_path("${FIVP_TEST_PACKAGE}" resolved ROOT "${TEST_SCOPE}")
        else()
            fivp_dependency_path("${FIVP_TEST_PACKAGE}" resolved)
        endif()
    elseif(FIVP_TEST_ACTION STREQUAL "scoped-paths")
        set(FIVP_FPNEW_SOURCE_DIR "${TEST_ROOT}/stale fpnew" CACHE PATH "" FORCE)
        fivp_dependency_path(fpnew first ROOT "${TEST_SCOPE_FIRST}")
        fivp_dependency_path(fpnew second ROOT "${TEST_SCOPE_SECOND}")
        fivp_dependency_path(fpnew first_again ROOT "${TEST_SCOPE_FIRST}")
        set(resolved "${first}\n${second}\n${first_again}")
    elseif(FIVP_TEST_ACTION STREQUAL "patch")
        fivp_patch_dependency(etiss "${TEST_SOURCE_DIR}" "${TEST_PATCH}" resolved)
    elseif(FIVP_TEST_ACTION STREQUAL "export")
        if(NOT DEFINED TEST_STAGE_NAME)
            set(TEST_STAGE_NAME etiss-unpatched)
        endif()
        fivp_export_dependency("${TEST_STAGE_NAME}" "${TEST_SOURCE_DIR}" resolved)
    else()
        message(FATAL_ERROR "Unknown test action: ${FIVP_TEST_ACTION}")
    endif()
    file(WRITE "${TEST_RESULT}" "${resolved}")
    return()
endif()

find_program(TEST_GIT git REQUIRED)
find_program(TEST_SH sh REQUIRED)
get_filename_component(test_script "${CMAKE_CURRENT_LIST_FILE}" ABSOLUTE)
if(NOT DEFINED TEST_ROOT)
    set(TEST_ROOT "${CMAKE_CURRENT_BINARY_DIR}/dependency-tests")
endif()
string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef test_id)
set(TEST_ROOT "${TEST_ROOT}/run-${test_id}")
get_filename_component(TEST_ROOT "${TEST_ROOT}" ABSOLUTE)
set(source "${TEST_ROOT}/source with spaces")
set(nested_origin "${TEST_ROOT}/nested origin")
set(dependency_root "${TEST_ROOT}/manifest root")
set(patch "${TEST_ROOT}/dependency.patch")
file(MAKE_DIRECTORY "${source}" "${nested_origin}" "${dependency_root}")

function(init_repo path)
    run_checked("${TEST_GIT}" init --quiet "${path}")
    run_checked("${TEST_GIT}" -C "${path}" config user.name "FIVP dependency test")
    run_checked("${TEST_GIT}" -C "${path}" config user.email "dependency-test@example.invalid")
    run_checked("${TEST_GIT}" -C "${path}" config commit.gpgsign false)
    run_checked("${TEST_GIT}" -C "${path}" config core.hooksPath "${TEST_ROOT}/no-hooks")
endfunction()

function(commit_all path message)
    run_checked("${TEST_GIT}" -C "${path}" add -A)
    run_checked("${TEST_GIT}" -C "${path}" commit --quiet -m "${message}")
endfunction()

function(write_manifest)
    run_checked("${TEST_GIT}" -C "${source}" rev-parse HEAD)
    string(STRIP "${command_output}" revision)
    set(manifest "package:\n  name: dependency_test\ndependencies:\n")
    set(lock "packages:\n")
    foreach(package etiss etiss-sc scc vpvper)
        string(APPEND manifest "  ${package}: {git: '${source}', rev: '${revision}'}\n")
        string(APPEND lock "  ${package}:\n    revision: ${revision}\n    version: null\n    source:\n      Git: ${source}\n    dependencies: []\n")
        file(WRITE "${dependency_root}/${package}-path.txt" "${source}\n")
    endforeach()
    file(WRITE "${dependency_root}/Bender.yml" "${manifest}")
    file(WRITE "${dependency_root}/Bender.lock" "${lock}")
endfunction()

function(write_patch replacement)
    file(WRITE "${patch}"
        "diff --git a/dependency.txt b/dependency.txt\n--- a/dependency.txt\n+++ b/dependency.txt\n@@ -1 +1 @@\n-enabled=off\n+enabled=${replacement}\n")
endfunction()

function(write_scope root checkout)
    run_checked("${TEST_GIT}" -C "${checkout}" rev-parse HEAD)
    string(STRIP "${command_output}" revision)
    set(manifest "package:\n  name: scoped_dependency_test\ndependencies:\n")
    set(lock "packages:\n")
    foreach(package IN LISTS ARGN)
        string(APPEND manifest "  ${package}: {git: '${checkout}', rev: '${revision}'}\n")
        string(APPEND lock "  ${package}:\n    revision: ${revision}\n    version: null\n    source:\n      Git: ${checkout}\n    dependencies: []\n")
        file(WRITE "${root}/${package}-path.txt" "${checkout}\n")
    endforeach()
    file(WRITE "${root}/Bender.yml" "${manifest}")
    file(WRITE "${root}/Bender.lock" "${lock}")
endfunction()

function(run_case name action outcome diagnostic)
    set(result_file "${TEST_ROOT}/result-${name}.txt")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -DFIVP_TEST_CHILD=ON
            "-DTEST_ROOT=${TEST_ROOT}" "-DTEST_SOURCE_DIR=${source}"
            "-DTEST_PATCH=${patch}" "-DTEST_RESULT=${result_file}"
            "-DFIVP_DEPENDENCY_ROOT=${dependency_root}"
            "-DFIVP_BENDER_EXECUTABLE=${fake_bender}"
            "-DFIVP_TEST_ACTION=${action}" -DFIVP_TEST_PACKAGE=etiss
            ${ARGN} -P "${test_script}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error
        TIMEOUT 20)
    set(transcript "${output}${error}")
    if(outcome STREQUAL "success")
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "${name}: expected success (${result})\n${transcript}\nFixture: ${TEST_ROOT}")
        endif()
        file(READ "${result_file}" resolved)
        set(last_resolved "${resolved}" PARENT_SCOPE)
    else()
        if(result EQUAL 0)
            message(FATAL_ERROR "${name}: expected failure\nFixture: ${TEST_ROOT}")
        endif()
        if(NOT transcript MATCHES "${diagnostic}")
            message(FATAL_ERROR "${name}: expected diagnostic '${diagnostic}'\n${transcript}\nFixture: ${TEST_ROOT}")
        endif()
    endif()
endfunction()

init_repo("${nested_origin}")
file(WRITE "${nested_origin}/nested.txt" "nested original\n")
commit_all("${nested_origin}" "initial nested dependency")
init_repo("${source}")
file(WRITE "${source}/dependency.txt" "enabled=off\n")
file(WRITE "${source}/.gitignore" "build/\n")
run_checked("${TEST_GIT}" -c protocol.file.allow=always -C "${source}"
    submodule add --quiet "${nested_origin}" "third_party/nested")
commit_all("${source}" "initial dependency with pinned submodule")
file(MAKE_DIRECTORY "${source}/build")
file(WRITE "${source}/build/ignored-artifact" "keep the original checkout untouched\n")
write_manifest()
write_patch(on)

# The fake tool models only Bender's command boundary. Checkout contents,
# revisions, nested repositories, patch application and cache reuse are real.
file(WRITE "${TEST_ROOT}/fake-bender.cmake" [=[
cmake_minimum_required(VERSION 3.19)
if(CMAKE_ARGV4 STREQUAL "--version")
    set(version "0.32.1")
    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/fake-version.txt")
        file(READ "${CMAKE_CURRENT_LIST_DIR}/fake-version.txt" version)
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E echo "bender ${version}")
    return()
endif()
if(NOT CMAKE_ARGV4 STREQUAL "-d" OR NOT CMAKE_ARGV6 STREQUAL "path"
   OR NOT CMAKE_ARGV7 STREQUAL "--checkout" OR NOT CMAKE_ARGC EQUAL 9)
    message(FATAL_ERROR "Unexpected fake Bender invocation")
endif()
set(root "${CMAKE_ARGV5}")
set(package "${CMAKE_ARGV8}")
file(APPEND "${root}/bender-commands.log" "path --checkout ${package}\n")
if(EXISTS "${root}/mutate-lock")
    file(APPEND "${root}/Bender.lock" "# unexpectedly rewritten\n")
endif()
file(READ "${root}/${package}-path.txt" checkout)
string(STRIP "${checkout}" checkout)
execute_process(COMMAND "${CMAKE_COMMAND}" -E echo "${checkout}")
]=])
set(fake_bender "${TEST_ROOT}/fake bender")
# Shell-quote the two paths rather than interpolating them as shell syntax.
string(REPLACE "'" "'\"'\"'" quoted_cmake "${CMAKE_COMMAND}")
string(REPLACE "'" "'\"'\"'" quoted_script "${TEST_ROOT}/fake-bender.cmake")
file(WRITE "${fake_bender}"
    "#!${TEST_SH}\nexec '${quoted_cmake}' -P '${quoted_script}' -- \"$@\"\n")
file(CHMOD "${fake_bender}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)

file(SHA256 "${dependency_root}/Bender.lock" lock_hash)
foreach(package etiss etiss-sc scc vpvper)
    run_case("resolve-${package}" path success "" "-DFIVP_TEST_PACKAGE=${package}")
    expect_equal("${last_resolved}" "${source}" "Resolved ${package} checkout")
endforeach()
file(SHA256 "${dependency_root}/Bender.lock" after_lock_hash)
expect_equal("${after_lock_hash}" "${lock_hash}" "Resolution must preserve the lockfile")
file(READ "${dependency_root}/bender-commands.log" calls)
foreach(package etiss etiss-sc scc vpvper)
    if(NOT calls MATCHES "path --checkout ${package}")
        message(FATAL_ERROR "No Bender checkout request for ${package}")
    endif()
endforeach()

# Different cores can pin incompatible versions of a package. Resolve them in
# one CMake process, including a repeated lookup after the shared cache changed.
set(scope_first "${dependency_root}/core scopes/cv32e40p")
set(scope_second_relative "core scopes/uquintus")
set(scope_second "${dependency_root}/${scope_second_relative}")
write_scope("${scope_first}" "${source}" cv32e40p cv32e40s cva6 fpnew)
write_scope("${scope_second}" "${nested_origin}" uquintus fpnew axitlm)
run_case(scoped-fpnew-cache scoped-paths success ""
    "-DTEST_SCOPE_FIRST=${scope_first}" "-DTEST_SCOPE_SECOND=${scope_second_relative}")
expect_equal("${last_resolved}" "${source}\n${nested_origin}\n${source}"
    "Scoped FPnew paths must remain independent of cached results")
expect_file("${scope_first}/bender-commands.log" "path --checkout fpnew\npath --checkout fpnew\n")
expect_file("${scope_second}/bender-commands.log" "path --checkout fpnew\n")
foreach(package cv32e40p cv32e40s cva6)
    run_case("resolve-${package}" path success ""
        "-DFIVP_TEST_PACKAGE=${package}" "-DTEST_SCOPE=${scope_first}")
    expect_equal("${last_resolved}" "${source}" "Resolved scoped ${package} checkout")
endforeach()
foreach(package uquintus axitlm)
    run_case("resolve-${package}" path success ""
        "-DFIVP_TEST_PACKAGE=${package}" "-DTEST_SCOPE=${scope_second_relative}")
    expect_equal("${last_resolved}" "${nested_origin}" "Resolved scoped ${package} checkout")
endforeach()

# Retired FetchContent overrides must not silently bypass a core's Bender graph.
foreach(package CV32E40P_RTL CV32E40S_RTL CVA6_RTL UQUINTUS_RTL FPNEW_RTL AXITLM)
    run_case("retired-override-${package}" path failure
        "FETCHCONTENT_SOURCE_DIR_${package} is retired"
        "-DFETCHCONTENT_SOURCE_DIR_${package}=${source}")
    run_case("empty-override-${package}" path success ""
        "-DFETCHCONTENT_SOURCE_DIR_${package}=")
    expect_equal("${last_resolved}" "${source}" "Empty retired override ${package}")
endforeach()

# A valid top-level lock cannot stand in for a missing or changed scoped lock.
file(MAKE_DIRECTORY "${dependency_root}/core scopes/missing lock")
file(COPY "${scope_first}/Bender.yml" DESTINATION "${dependency_root}/core scopes/missing lock")
run_case(scoped-missing-lock path failure "Bender.lock is required"
    -DFIVP_TEST_PACKAGE=fpnew "-DTEST_SCOPE=core scopes/missing lock")
file(READ "${scope_second}/Bender.lock" original_scope_lock)
file(WRITE "${scope_second}/mutate-lock" "")
run_case(scoped-changed-lock path failure "Bender.lock changed"
    -DFIVP_TEST_PACKAGE=fpnew "-DTEST_SCOPE=${scope_second_relative}")
file(REMOVE "${scope_second}/mutate-lock")
file(WRITE "${scope_second}/Bender.lock" "${original_scope_lock}")
file(SHA256 "${dependency_root}/Bender.lock" after_lock_hash)
expect_equal("${after_lock_hash}" "${lock_hash}" "Scoped resolution must preserve the top-level lockfile")

file(MAKE_DIRECTORY "${TEST_ROOT}/missing-lock")
file(COPY "${dependency_root}/Bender.yml" DESTINATION "${TEST_ROOT}/missing-lock")
run_case(missing-lock path failure "Bender.lock is required"
    "-DFIVP_DEPENDENCY_ROOT=${TEST_ROOT}/missing-lock")
run_case(missing-tool path failure "Bender.*is required"
    "-DFIVP_BENDER_EXECUTABLE=${TEST_ROOT}/missing-bender")
file(WRITE "${TEST_ROOT}/fake-version.txt" "0.31.0")
run_case(old-tool path failure "Bender.*is required")
file(REMOVE "${TEST_ROOT}/fake-version.txt")
file(READ "${dependency_root}/Bender.lock" original_lock)
file(WRITE "${dependency_root}/mutate-lock" "")
run_case(changed-lock path failure "Bender.lock changed")
file(REMOVE "${dependency_root}/mutate-lock")
file(WRITE "${dependency_root}/Bender.lock" "${original_lock}")

# Every nested Gitlink must be available before any dependency can be used.
file(RENAME "${source}/third_party/nested" "${TEST_ROOT}/temporarily-missing")
run_case(missing-submodule path failure "Dependency submodule is missing")
run_case(export-missing-submodule export failure "Dependency submodule is missing")
file(RENAME "${TEST_ROOT}/temporarily-missing" "${source}/third_party/nested")

run_case(first-export export success "" "-DTEST_PATCH=${TEST_ROOT}/nonexistent.patch")
set(exported "${last_resolved}")
if(exported STREQUAL source)
    message(FATAL_ERROR "Export helper returned the original checkout instead of a build copy")
endif()
expect_file("${exported}/dependency.txt" "enabled=off\n")
expect_file("${exported}/third_party/nested/nested.txt" "nested original\n")
if(EXISTS "${exported}/.git" OR EXISTS "${exported}/third_party/nested/.git"
   OR EXISTS "${exported}/build/ignored-artifact")
    message(FATAL_ERROR "Unpatched export copied Git metadata or ignored build artifacts")
endif()
file(WRITE "${exported}/generated-file" "preserved on unchanged reconfiguration\n")
run_case(unchanged-export export success "")
expect_equal("${last_resolved}" "${exported}" "Stable unpatched-copy path")
expect_file("${exported}/generated-file" "preserved on unchanged reconfiguration\n")

run_case(first-patch patch success "")
set(staged "${last_resolved}")
if(staged STREQUAL source)
    message(FATAL_ERROR "Patch helper returned the pristine source instead of a build copy")
endif()
expect_file("${staged}/dependency.txt" "enabled=on\n")
expect_file("${staged}/third_party/nested/nested.txt" "nested original\n")
run_case(empty-patch patch failure "Dependency patch is required" -DTEST_PATCH=)
expect_file("${staged}/dependency.txt" "enabled=on\n")
if(EXISTS "${staged}/.git" OR EXISTS "${staged}/third_party/nested/.git"
   OR EXISTS "${staged}/build/ignored-artifact")
    message(FATAL_ERROR "Patch export copied Git metadata or ignored build artifacts")
endif()
file(WRITE "${staged}/reuse-marker" "preserved on unchanged reconfiguration\n")
run_case(unchanged-patch patch success "")
expect_equal("${last_resolved}" "${staged}" "Stable patch-copy path")
expect_file("${staged}/reuse-marker" "preserved on unchanged reconfiguration\n")

write_patch(revised)
run_case(changed-patch patch success "")
expect_file("${staged}/dependency.txt" "enabled=revised\n")
if(EXISTS "${staged}/reuse-marker")
    message(FATAL_ERROR "Changed patch did not invalidate the previous build copy")
endif()

# A bad replacement patch must not destroy the last successful staged source.
file(WRITE "${patch}" "this is not a patch\n")
run_case(invalid-patch patch failure "Dependency patch does not apply")
expect_file("${staged}/dependency.txt" "enabled=revised\n")

# Removing a patch must invalidate a previously patched export of the same name,
# including generated files that might otherwise retain obsolete ISA settings.
file(WRITE "${staged}/generated-file" "obsolete patched build input\n")
run_case(remove-patch export success "" -DTEST_STAGE_NAME=etiss)
expect_equal("${last_resolved}" "${staged}" "Stable path when removing a patch")
expect_file("${staged}/dependency.txt" "enabled=off\n")
if(EXISTS "${staged}/generated-file")
    message(FATAL_ERROR "Removing a patch retained generated files from the patched copy")
endif()
write_patch(revised)
run_case(restore-patch patch success "")
expect_file("${staged}/dependency.txt" "enabled=revised\n")

# Changes to a committed nested dependency must be reflected in the next copy.
init_repo("${source}/third_party/nested")
file(WRITE "${source}/third_party/nested/nested.txt" "nested updated\n")
commit_all("${source}/third_party/nested" "update nested dependency")
commit_all("${source}" "advance pinned nested revision")
write_manifest()
run_case(changed-export-revision export success "")
expect_file("${exported}/third_party/nested/nested.txt" "nested updated\n")
expect_file("${exported}/dependency.txt" "enabled=off\n")
if(EXISTS "${exported}/generated-file")
    message(FATAL_ERROR "Changed source revision did not invalidate the unpatched copy")
endif()
run_case(changed-revision patch success "")
expect_file("${staged}/third_party/nested/nested.txt" "nested updated\n")
expect_file("${staged}/dependency.txt" "enabled=revised\n")
run_checked("${TEST_GIT}" -C "${source}/third_party/nested" rev-parse HEAD)
string(STRIP "${command_output}" nested_revision)
run_checked("${TEST_GIT}" -C "${source}/third_party/nested" checkout --quiet HEAD~1)
run_case(wrong-submodule-revision path failure "Dependency submodule revision mismatch")
run_case(export-wrong-submodule-revision export failure "Dependency submodule revision mismatch")
expect_file("${exported}/third_party/nested/nested.txt" "nested updated\n")
run_checked("${TEST_GIT}" -C "${source}/third_party/nested" checkout --quiet "${nested_revision}")

# Reject unstaged, staged and untracked source edits, including nested edits.
file(APPEND "${source}/dependency.txt" "local edit\n")
run_case(dirty-checkout-path path failure "Dirty dependency source")
run_case(dirty-tracked patch failure "Dirty dependency source")
run_case(export-dirty-tracked export failure "Dirty dependency source")
expect_file("${exported}/dependency.txt" "enabled=off\n")
run_checked("${TEST_GIT}" -C "${source}" checkout -- dependency.txt)
file(WRITE "${source}/untracked.txt" "local file\n")
run_case(dirty-untracked patch failure "Dirty dependency source")
run_case(export-dirty-untracked export failure "Dirty dependency source")
file(REMOVE "${source}/untracked.txt")
file(APPEND "${source}/dependency.txt" "staged edit\n")
run_checked("${TEST_GIT}" -C "${source}" add dependency.txt)
run_case(dirty-staged patch failure "Dirty dependency source")
run_case(export-dirty-staged export failure "Dirty dependency source")
run_checked("${TEST_GIT}" -C "${source}" reset --quiet HEAD -- dependency.txt)
run_checked("${TEST_GIT}" -C "${source}" checkout -- dependency.txt)
file(APPEND "${source}/third_party/nested/nested.txt" "local nested edit\n")
run_case(dirty-nested patch failure "Dirty dependency source")
run_case(export-dirty-nested export failure "Dirty dependency source")
run_checked("${TEST_GIT}" -C "${source}/third_party/nested" checkout -- nested.txt)

run_case(clean-after-failures patch success "")
run_case(export-clean-after-failures export success "")

# Normal builds must reconfigure when dependency inputs change. Use the same
# Git fixtures and fake Bender through a real, compiler-free CMake project.
find_program(TEST_BUILD_TOOL NAMES ninja make gmake REQUIRED)
get_filename_component(build_tool_name "${TEST_BUILD_TOOL}" NAME)
if(build_tool_name STREQUAL "ninja")
    set(test_generator Ninja)
else()
    set(test_generator "Unix Makefiles")
endif()
set(reconfigure_source "${TEST_ROOT}/reconfigure project")
set(reconfigure_build "${TEST_ROOT}/reconfigure build")
file(MAKE_DIRECTORY "${reconfigure_source}")
file(WRITE "${reconfigure_source}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.19)
project(dependency_reconfigure NONE)
include("${TEST_HELPER}")
fivp_dependency_path(etiss raw_source)
fivp_patch_dependency(etiss "${raw_source}" "${TEST_PATCH}" staged_source)
fivp_export_dependency(etiss-unpatched "${raw_source}" exported_source)
fivp_dependency_path(fpnew first_scope_source ROOT "${TEST_SCOPE_FIRST}")
fivp_dependency_path(fpnew second_scope_source ROOT "${TEST_SCOPE_SECOND}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/scoped-paths.txt"
    "${first_scope_source}\n${second_scope_source}\n")
file(APPEND "${CMAKE_CURRENT_BINARY_DIR}/configure-runs.txt" "configure\n")
add_custom_target(check_stage ALL
    COMMAND "${CMAKE_COMMAND}" -E compare_files
        "${staged_source}/dependency.txt" "${CMAKE_CURRENT_SOURCE_DIR}/expected.txt"
    COMMAND "${CMAKE_COMMAND}" -E compare_files
        "${exported_source}/dependency.txt" "${raw_source}/dependency.txt"
    VERBATIM)
]=])
file(WRITE "${reconfigure_source}/expected.txt" "enabled=revised\n")
run_checked("${CMAKE_COMMAND}" -G "${test_generator}"
    "-DCMAKE_MAKE_PROGRAM=${TEST_BUILD_TOOL}"
    "-DTEST_HELPER=${CMAKE_CURRENT_LIST_DIR}/../cmake/FivpDependencies.cmake"
    "-DTEST_PATCH=${patch}" "-DFIVP_DEPENDENCY_ROOT=${dependency_root}"
    "-DTEST_SCOPE_FIRST=${scope_first}" "-DTEST_SCOPE_SECOND=${scope_second_relative}"
    "-DFIVP_BENDER_EXECUTABLE=${fake_bender}"
    -S "${reconfigure_source}" -B "${reconfigure_build}")
run_checked("${CMAKE_COMMAND}" --build "${reconfigure_build}")
set(configure_runs "configure\n")
expect_file("${reconfigure_build}/configure-runs.txt" "${configure_runs}")
expect_file("${reconfigure_build}/scoped-paths.txt" "${source}\n${nested_origin}\n")
write_patch(automatic)
file(WRITE "${reconfigure_source}/expected.txt" "enabled=automatic\n")
run_checked("${CMAKE_COMMAND}" --build "${reconfigure_build}")
string(APPEND configure_runs "configure\n")
expect_file("${reconfigure_build}/configure-runs.txt" "${configure_runs}")
foreach(input Bender.yml Bender.lock)
    file(APPEND "${dependency_root}/${input}" "# Reconfigure after dependency input changes.\n")
    run_checked("${CMAKE_COMMAND}" --build "${reconfigure_build}")
    string(APPEND configure_runs "configure\n")
    expect_file("${reconfigure_build}/configure-runs.txt" "${configure_runs}")
endforeach()
foreach(scope "${scope_first}" "${scope_second}")
    foreach(input Bender.yml Bender.lock)
        file(APPEND "${scope}/${input}" "# Reconfigure after scoped dependency input changes.\n")
        run_checked("${CMAKE_COMMAND}" --build "${reconfigure_build}")
        string(APPEND configure_runs "configure\n")
        expect_file("${reconfigure_build}/configure-runs.txt" "${configure_runs}")
        expect_file("${reconfigure_build}/scoped-paths.txt" "${source}\n${nested_origin}\n")
    endforeach()
endforeach()

expect_file("${source}/dependency.txt" "enabled=off\n")
expect_file("${source}/third_party/nested/nested.txt" "nested updated\n")
expect_file("${source}/build/ignored-artifact" "keep the original checkout untouched\n")
run_checked("${TEST_GIT}" -C "${source}" status --porcelain --untracked-files=all)
expect_equal("${command_output}" "" "Pristine dependency status after staging")
file(REMOVE_RECURSE "${TEST_ROOT}")
message(STATUS "Dependency resolution and source-staging regression tests passed")
