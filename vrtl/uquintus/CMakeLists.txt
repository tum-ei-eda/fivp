# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Chair of EDA, Technical University of Munich

cmake_minimum_required(VERSION 3.19)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/FivpRtlSources.cmake")
fivp_dependency_path(uquintus uquintus_rtl_SOURCE_DIR ROOT "${CMAKE_CURRENT_SOURCE_DIR}")

option(FIVP_UQUINTUS_SACC "Enable native third-source SACC in the Uquintus RV32IM profile" OFF)
if(FIVP_UQUINTUS_SACC)
    set(uquintus_sacc 1)
else()
    set(uquintus_sacc 0)
endif()

# Both profiles use the same patched source, with SACC selected only at
# elaboration. The combined CompaSPEc overlay keeps the pinned Bender checkout
# read-only and records the original patch hashes and study revision.
fivp_patch_dependency(uquintus-sacc "${uquintus_rtl_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/patches/native-sacc-third-source.patch" RTL_DIR)
set(RTL_DIR "${RTL_DIR}" PARENT_SCOPE)
set(TOP_NAME uquintus PARENT_SCOPE)

# Uquintus generates these selector constants from its canonical JSON catalog.
# Generate the same guarded header without requiring the upstream test runner
# or duplicating selector numbers in FIVP. Keep the upstream checkout read-only.
set(selector_catalog "${RTL_DIR}/config/selectors.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${selector_catalog}" "${RTL_DIR}/Bender.yml"
    "${uquintus_rtl_SOURCE_DIR}/config/selectors.json"
    "${uquintus_rtl_SOURCE_DIR}/Bender.yml")
file(READ "${selector_catalog}" selectors)
string(JSON selector_count LENGTH "${selectors}")
math(EXPR selector_last "${selector_count} - 1")
set(selector_header "// Generated from Uquintus config/selectors.json; do not edit.\n`ifndef UQU_CONFIG_VH\n`define UQU_CONFIG_VH\n")
foreach(selector_index RANGE ${selector_last})
    string(JSON selector MEMBER "${selectors}" ${selector_index})
    string(JSON choice_count LENGTH "${selectors}" "${selector}")
    math(EXPR choice_last "${choice_count} - 1")
    foreach(choice_index RANGE ${choice_last})
        string(JSON choice MEMBER "${selectors}" "${selector}" ${choice_index})
        string(JSON macro GET "${selectors}" "${selector}" "${choice}" macro)
        string(JSON value GET "${selectors}" "${selector}" "${choice}" value)
        string(APPEND selector_header "`define ${macro} ${value}\n")
    endforeach()
endforeach()
string(APPEND selector_header "`endif\n")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/uqu_config.vh"
    CONTENT "${selector_header}" @ONLY)

# Use the pinned upstream RTL target and its source ordering. The wrapper
# disables Zfinx, so select only Uquintus's own package, as its test runner does
# when imported HDL is disabled. The shared reader excludes dependency sources.
fivp_bender_sources(uquintus_rtl ROOT "${CMAKE_CURRENT_SOURCE_DIR}"
    PACKAGE uquintus TARGETS rtl)

# Bender resolves the clean, pinned package. Preserve its source ordering and
# include directories while compiling the corresponding patched export.
foreach(kind SRCS INCLUDE_DIRS)
    set(staged_paths)
    foreach(path IN LISTS uquintus_rtl_${kind})
        file(RELATIVE_PATH relative "${uquintus_rtl_SOURCE_DIR}" "${path}")
        if(IS_ABSOLUTE "${relative}" OR relative MATCHES "^[.][.](/|$)")
            message(FATAL_ERROR "Uquintus ${kind} path is outside its pinned package: ${path}")
        endif()
        set(staged_path "${RTL_DIR}/${relative}")
        if(NOT EXISTS "${staged_path}")
            message(FATAL_ERROR "Uquintus patched export is missing: ${staged_path}")
        endif()
        list(APPEND staged_paths "${staged_path}")
    endforeach()
    set(uquintus_rtl_${kind} "${staged_paths}")
endforeach()
set(RTL_SRCS ${uquintus_rtl_SRCS} "${CMAKE_CURRENT_SOURCE_DIR}/uquintus_top.sv"
    PARENT_SCOPE)
set(RTL_INCLUDE_DIRS "${CMAKE_CURRENT_BINARY_DIR}" ${uquintus_rtl_INCLUDE_DIRS}
    PARENT_SCOPE)
set(VERILATE_ARGS
    ${uquintus_rtl_DEFINES}
    -GISA_XSACC=${uquintus_sacc}
    -sv -O3 --unroll-count 256 --pins-bv 2
    -Werror-PINMISSING -Wno-fatal -Wno-PINCONNECTEMPTY
    -Wno-DECLFILENAME -Wno-UNUSED -Wno-WIDTH
    --savable
    PARENT_SCOPE
)
