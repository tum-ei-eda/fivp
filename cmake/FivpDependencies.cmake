# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Chair of EDA, Technical University of Munich

include_guard(GLOBAL)

# The dependency root is independent of the directory that includes this module.
# Tests can point it at an isolated Bender project before including the module.
if(NOT DEFINED FIVP_DEPENDENCY_ROOT)
    get_filename_component(FIVP_DEPENDENCY_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

# Old FetchContent cache overrides must not silently stop selecting their source.
foreach(_name CV32E40P_RTL CV32E40S_RTL CVA6_RTL UQUINTUS_RTL FPNEW_RTL AXITLM)
    set(_override "FETCHCONTENT_SOURCE_DIR_${_name}")
    if(DEFINED ${_override} AND NOT "${${_override}}" STREQUAL "")
        message(FATAL_ERROR
            "${_override} is retired. Select sources through the core's Bender.yml/Bender.lock "
            "or Bender.local; remove the old override or use a fresh build directory. "
            "See docs/dependencies.md.")
    endif()
endforeach()

find_package(Git REQUIRED)

function(_fivp_git source)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env
            --unset=GIT_DIR --unset=GIT_WORK_TREE GIT_OPTIONAL_LOCKS=0
            "${GIT_EXECUTABLE}" -C "${source}" ${ARGN}
        RESULT_VARIABLE _result OUTPUT_VARIABLE _output ERROR_VARIABLE _error
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "Could not inspect dependency source ${source}: ${_error}")
    endif()
    set(_FIVP_GIT_OUTPUT "${_output}" PARENT_SCOPE)
endfunction()

# Inspect every Git repository rather than treating a flattened source directory
# as a checkout of its enclosing project. Submodules must match their gitlinks.
# Each entry records a relative directory and immutable commit for git archive.
function(_fivp_source_entries source relative expected outvar)
    if(NOT IS_DIRECTORY "${source}")
        message(FATAL_ERROR "Dependency submodule is missing: ${source}. Run bender checkout with Git submodules enabled.")
    endif()
    _fivp_git("${source}" rev-parse --show-toplevel)
    get_filename_component(_top "${_FIVP_GIT_OUTPUT}" REALPATH)
    get_filename_component(_source "${source}" REALPATH)
    if(NOT _top STREQUAL _source)
        message(FATAL_ERROR "Dependency source is not a Git checkout: ${source}. Run bender checkout with Git submodules enabled.")
    endif()
    _fivp_git("${source}" rev-parse HEAD)
    set(_revision "${_FIVP_GIT_OUTPUT}")
    if(expected AND NOT _revision STREQUAL expected)
        message(FATAL_ERROR
            "Dependency submodule revision mismatch at ${source}: expected ${expected}, found ${_revision}. "
            "Restore the pinned checkout with bender checkout.")
    endif()
    _fivp_git("${source}" status --porcelain=v1 --untracked-files=all --ignore-submodules=all)
    if(NOT _FIVP_GIT_OUTPUT STREQUAL "")
        message(FATAL_ERROR
            "Dirty dependency source: ${source}\n${_FIVP_GIT_OUTPUT}\n"
            "Preserve your edits separately and restore the pinned checkout before configuring FIVP.")
    endif()
    set(_entries "${relative}|${_revision}")
    _fivp_git("${source}" ls-tree -r --full-tree "${_revision}")
    string(REPLACE "\n" ";" _tree "${_FIVP_GIT_OUTPUT}")
    foreach(_entry IN LISTS _tree)
        if(_entry MATCHES "^160000 commit ([0-9a-f]+)\t(.+)$")
            set(_child_revision "${CMAKE_MATCH_1}")
            set(_child "${CMAKE_MATCH_2}")
            if(_child MATCHES "[|;\n\r]" OR _child MATCHES "^\"")
                message(FATAL_ERROR "Unsupported dependency submodule path: ${_child}")
            endif()
            if(relative STREQUAL ".")
                set(_child_relative "${_child}")
            else()
                set(_child_relative "${relative}/${_child}")
            endif()
            _fivp_source_entries("${source}/${_child}" "${_child_relative}" "${_child_revision}" _children)
            list(APPEND _entries ${_children})
        endif()
    endforeach()
    set(${outvar} "${_entries}" PARENT_SCOPE)
endfunction()

function(fivp_dependency_path package outvar)
    cmake_parse_arguments(PARSE_ARGV 2 dependency "" "ROOT" "")
    if(dependency_UNPARSED_ARGUMENTS OR dependency_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "fivp_dependency_path expects a package, output variable and optional ROOT directory.")
    endif()
    if(NOT package MATCHES "^(etiss|etiss-sc|scc|vpvper|cv32e40p|cv32e40s|cva6|uquintus|fpnew|axitlm)$")
        message(FATAL_ERROR "Unknown FIVP dependency: ${package}")
    endif()
    if(dependency_ROOT)
        get_filename_component(_root "${dependency_ROOT}" ABSOLUTE BASE_DIR "${FIVP_DEPENDENCY_ROOT}")
    else()
        set(_root "${FIVP_DEPENDENCY_ROOT}")
    endif()
    # Each core has an independent graph: CV32E40P and Uquintus require
    # incompatible FPnew revisions. Track the scope used by this lookup.
    if(NOT CMAKE_SCRIPT_MODE_FILE)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            "${_root}/Bender.yml" "${_root}/Bender.lock")
        if(EXISTS "${_root}/Bender.local")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_root}/Bender.local")
        endif()
    endif()
    set(_lock "${_root}/Bender.lock")
    if(NOT EXISTS "${_lock}")
        message(FATAL_ERROR "Bender.lock is required at ${_lock}. Restore the checked-in lock file before configuring FIVP.")
    endif()
    find_program(FIVP_BENDER_EXECUTABLE NAMES bender DOC "Bender dependency manager (>= 0.32.1)")
    if(NOT FIVP_BENDER_EXECUTABLE)
        message(FATAL_ERROR "Bender >= 0.32.1 is required. Install bender or set FIVP_BENDER_EXECUTABLE.")
    endif()
    execute_process(COMMAND "${FIVP_BENDER_EXECUTABLE}" --version
        RESULT_VARIABLE _version_result OUTPUT_VARIABLE _version_output ERROR_VARIABLE _version_error
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT _version_result EQUAL 0 OR NOT _version_output MATCHES "([0-9]+\\.[0-9]+\\.[0-9]+)")
        message(FATAL_ERROR "Bender >= 0.32.1 is required; could not read the version from ${FIVP_BENDER_EXECUTABLE}: ${_version_error}")
    endif()
    set(_version "${CMAKE_MATCH_1}")
    if(_version VERSION_LESS "0.32.1")
        message(FATAL_ERROR "Bender >= 0.32.1 is required; found ${_version} at ${FIVP_BENDER_EXECUTABLE}.")
    endif()

    file(SHA256 "${_lock}" _lock_before)
    execute_process(COMMAND "${FIVP_BENDER_EXECUTABLE}" -d "${_root}" path --checkout "${package}"
        RESULT_VARIABLE _result OUTPUT_VARIABLE _path ERROR_VARIABLE _error
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    file(SHA256 "${_lock}" _lock_after)
    if(NOT _lock_before STREQUAL _lock_after)
        message(FATAL_ERROR
            "Bender.lock changed while resolving ${package}. Review the manifest and lock file together; "
            "FIVP requires the checked-in dependency pins for ${_root}.")
    endif()
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "Bender dependency checkout failed for ${package}: ${_error}")
    endif()
    if(_path MATCHES "[\n\r;]" OR NOT IS_DIRECTORY "${_path}")
        message(FATAL_ERROR "Bender returned an invalid source path for ${package}: ${_path}")
    endif()
    get_filename_component(_path "${_path}" REALPATH)
    _fivp_source_entries("${_path}" "." "" _entries)
    string(TOUPPER "${package}" _cache_name)
    string(REPLACE "-" "_" _cache_name "${_cache_name}")
    set("FIVP_${_cache_name}_SOURCE_DIR" "${_path}" CACHE PATH "Raw Bender checkout for ${package}; resolved on each configure" FORCE)
    set(${outvar} "${_path}" PARENT_SCOPE)
endfunction()

function(_fivp_patch_check source patch reverse resultvar errorvar)
    # Git ignores a ceiling equal to its initial working directory. Stop at
    # the parent so a build inside the FIVP checkout cannot inherit its prefix
    # and silently skip every patch path.
    get_filename_component(_ceiling "${source}" DIRECTORY)
    set(_reverse)
    if(reverse)
        set(_reverse --reverse)
    endif()
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env --unset=GIT_DIR --unset=GIT_WORK_TREE
            "GIT_CEILING_DIRECTORIES=${_ceiling}" GIT_OPTIONAL_LOCKS=0
            "${GIT_EXECUTABLE}" -C "${source}" apply ${_reverse} --check "${patch}"
        RESULT_VARIABLE _result OUTPUT_VARIABLE _output ERROR_VARIABLE _error)
    set(${resultvar} "${_result}" PARENT_SCOPE)
    set(${errorvar} "${_output}${_error}" PARENT_SCOPE)
endfunction()

function(_fivp_stage_dependency name source patch outvar)
    if(NOT name MATCHES "^[a-z0-9][a-z0-9_-]*$")
        message(FATAL_ERROR "Invalid FIVP dependency staging name: ${name}")
    endif()
    get_filename_component(_source "${source}" REALPATH)
    if(NOT patch STREQUAL "")
        get_filename_component(_patch "${patch}" ABSOLUTE)
        if(NOT EXISTS "${_patch}")
            message(FATAL_ERROR "Dependency patch is missing: ${_patch}")
        endif()
        if(NOT CMAKE_SCRIPT_MODE_FILE)
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_patch}")
        endif()
    endif()
    if(NOT PROJECT_BINARY_DIR)
        message(FATAL_ERROR "PROJECT_BINARY_DIR is required for dependency staging.")
    endif()
    set(_destination "${PROJECT_BINARY_DIR}/_deps/fivp-${name}-src")
    file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/_deps")
    file(LOCK "${_destination}.lock" GUARD FUNCTION TIMEOUT 30 RESULT_VARIABLE _lock_result)
    if(NOT _lock_result STREQUAL "0")
        message(FATAL_ERROR "Could not lock dependency staging directory ${_destination}: ${_lock_result}")
    endif()

    _fivp_source_entries("${_source}" "." "" _entries)
    set(_patch_hash "unpatched")
    if(NOT patch STREQUAL "")
        file(SHA256 "${_patch}" _patch_hash)
    endif()
    string(SHA256 _signature "fivp-dependency-stage-v1\n${_source}\n${_entries}\n${_patch_hash}\n")
    set(_stamp "${_destination}/.fivp-source-stamp")
    if(EXISTS "${_stamp}")
        file(READ "${_stamp}" _old_signature)
        if(_old_signature STREQUAL "${_signature}\n")
            set(_check 0)
            if(NOT patch STREQUAL "")
                _fivp_patch_check("${_destination}" "${_patch}" TRUE _check _error)
            endif()
            if(_check EQUAL 0)
                set(${outvar} "${_destination}" PARENT_SCOPE)
                return()
            endif()
        endif()
    endif()

    # Export committed files, including each pinned submodule. Git metadata,
    # ignored build outputs and local worktree changes never enter the copy.
    # The last good staged tree is retained until the replacement is complete.
    set(_candidate "${_destination}.new")
    set(_archive "${_destination}.tar")
    file(REMOVE_RECURSE "${_candidate}")
    file(MAKE_DIRECTORY "${_candidate}")
    foreach(_entry IN LISTS _entries)
        string(REPLACE "|" ";" _parts "${_entry}")
        list(GET _parts 0 _relative)
        list(GET _parts 1 _revision)
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E env --unset=GIT_DIR --unset=GIT_WORK_TREE GIT_OPTIONAL_LOCKS=0
                "${GIT_EXECUTABLE}" -C "${_source}/${_relative}" archive --format=tar "${_revision}"
            RESULT_VARIABLE _result OUTPUT_FILE "${_archive}" ERROR_VARIABLE _error)
        if(NOT _result EQUAL 0)
            file(REMOVE "${_archive}")
            file(REMOVE_RECURSE "${_candidate}")
            message(FATAL_ERROR "Could not export dependency ${name}/${_relative}: ${_error}")
        endif()
        file(ARCHIVE_EXTRACT INPUT "${_archive}" DESTINATION "${_candidate}/${_relative}")
    endforeach()
    file(REMOVE "${_archive}")
    if(NOT patch STREQUAL "")
        _fivp_patch_check("${_candidate}" "${_patch}" FALSE _check _error)
        if(NOT _check EQUAL 0)
            file(REMOVE_RECURSE "${_candidate}")
            message(FATAL_ERROR "Dependency patch does not apply to ${name}: ${_patch}\n${_error}")
        endif()
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E env --unset=GIT_DIR --unset=GIT_WORK_TREE
                "GIT_CEILING_DIRECTORIES=${PROJECT_BINARY_DIR}/_deps" GIT_OPTIONAL_LOCKS=0
                "${GIT_EXECUTABLE}" -C "${_candidate}" apply "${_patch}"
            RESULT_VARIABLE _result OUTPUT_VARIABLE _output ERROR_VARIABLE _error)
        _fivp_patch_check("${_candidate}" "${_patch}" TRUE _check _check_error)
        if(NOT _result EQUAL 0 OR NOT _check EQUAL 0)
            file(REMOVE_RECURSE "${_candidate}")
            message(FATAL_ERROR "Could not apply dependency patch for ${name}: ${_error}${_check_error}")
        endif()
    endif()
    _fivp_source_entries("${_source}" "." "" _entries_after)
    set(_patch_hash_after "unpatched")
    if(NOT patch STREQUAL "")
        file(SHA256 "${_patch}" _patch_hash_after)
    endif()
    if(NOT _entries STREQUAL _entries_after OR NOT _patch_hash STREQUAL _patch_hash_after)
        file(REMOVE_RECURSE "${_candidate}")
        message(FATAL_ERROR "Dependency source or patch changed while staging ${name}; configure again.")
    endif()
    file(WRITE "${_candidate}/.fivp-source-stamp" "${_signature}\n")
    set(_backup "${_destination}.previous")
    file(REMOVE_RECURSE "${_backup}")
    if(EXISTS "${_destination}")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E rename "${_destination}" "${_backup}" RESULT_VARIABLE _result)
        if(NOT _result EQUAL 0)
            message(FATAL_ERROR "Could not preserve previous dependency copy: ${_destination}")
        endif()
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E rename "${_candidate}" "${_destination}" RESULT_VARIABLE _result)
    if(NOT _result EQUAL 0)
        if(EXISTS "${_backup}")
            execute_process(COMMAND "${CMAKE_COMMAND}" -E rename "${_backup}" "${_destination}")
        endif()
        message(FATAL_ERROR "Could not replace dependency copy: ${_destination}")
    endif()
    file(REMOVE_RECURSE "${_backup}")
    set(${outvar} "${_destination}" PARENT_SCOPE)
endfunction()

# ETISS generates files in its source tree, so even unpatched dependencies need
# an isolated export. Reuse leaves generated files in place until inputs change.
function(fivp_export_dependency name source outvar)
    _fivp_stage_dependency("${name}" "${source}" "" _staged)
    set(${outvar} "${_staged}" PARENT_SCOPE)
endfunction()

function(fivp_patch_dependency name source patch outvar)
    if(patch STREQUAL "")
        message(FATAL_ERROR "Dependency patch is required; use fivp_export_dependency for unpatched sources.")
    endif()
    _fivp_stage_dependency("${name}" "${source}" "${patch}" _staged)
    set(${outvar} "${_staged}" PARENT_SCOPE)
endfunction()
