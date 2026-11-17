# SPDX-License-Identifier: Apache-2.0
# Copyright 2022 Chair of EDA, Technical University of Munich

cmake_minimum_required(VERSION 3.19)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/FivpRtlSources.cmake")
fivp_dependency_path(cva6 cva6_rtl_SOURCE_DIR ROOT "${CMAKE_CURRENT_SOURCE_DIR}")

set(RTL_DIR ${cva6_rtl_SOURCE_DIR})
set(RTL_DIR ${RTL_DIR} PARENT_SCOPE)
set(TOP_NAME cva6 PARENT_SCOPE)
message("RTL_DIR: ${RTL_DIR}")

# The pinned upstream manifest owns the RTL ordering and WT_DCACHE define.
# Repair its stale paths and missing entries in a build-local manifest; source
# files still resolve to the unmodified, pinned dependency checkout.
fivp_bender_manifest(cva6 "${RTL_DIR}"
    PATCH "${CMAKE_CURRENT_SOURCE_DIR}/bender.patch"
    OUTPUT cva6_manifest_root)
fivp_bender_sources(cva6_rtl ROOT "${cva6_manifest_root}" TARGETS rtl)
set(RTL_SRCS ${cva6_rtl_SRCS} "${CMAKE_CURRENT_SOURCE_DIR}/cva6_top.sv"
    PARENT_SCOPE)
set(RTL_INCLUDE_DIRS ${cva6_rtl_INCLUDE_DIRS} PARENT_SCOPE)

set(VERILATE_ARGS
    -sv
    ${cva6_rtl_DEFINES}
    -O3
    --unroll-count 256
    --pins-bv 2
    -Werror-PINMISSING
    -Wno-fatal
    -Wno-PINCONNECTEMPTY
    -Wno-ASSIGNDLY
    -Wno-DECLFILENAME
    -Wno-UNUSED
    -Wno-UNOPTFLAT
    -Wno-style
    -Wno-CASEINCOMPLETE
    -Wno-LITENDIAN
    -Wno-UNOPT
    -Wno-WIDTH
    -Wno-BLKANDNBLK
    --savable
    PARENT_SCOPE
)
