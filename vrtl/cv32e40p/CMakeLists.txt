# SPDX-License-Identifier: Apache-2.0
# Copyright 2022 Chair of EDA, Technical University of Munich

cmake_minimum_required(VERSION 3.15 FATAL_ERROR)
fivp_dependency_path(cv32e40p cv32e40p_rtl_SOURCE_DIR ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
fivp_dependency_path(fpnew fpnew_rtl_SOURCE_DIR ROOT "${CMAKE_CURRENT_SOURCE_DIR}")

set(RTL_DIR ${cv32e40p_rtl_SOURCE_DIR})
set(RTL_DIR ${RTL_DIR} PARENT_SCOPE)
set(TOP_NAME cv32e40p_top PARENT_SCOPE)
message("RTL_DIR: ${RTL_DIR}")

include("${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/FivpRtlSources.cmake")

# The pinned core's Bender.yml predates its RTL renames. Its maintained flist
# supplies the core inventory; the adapter adds only the FP integration wrapper.
set(core_sources_root "${CMAKE_CURRENT_BINARY_DIR}/core-sources")
file(MAKE_DIRECTORY "${core_sources_root}")
configure_file(Sources.yml.in "${core_sources_root}/Bender.yml" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${RTL_DIR}/cv32e40p_manifest.flist")
fivp_bender_sources(core
    ROOT "${core_sources_root}"
    ENV "DESIGN_RTL_DIR=${RTL_DIR}/rtl"
    EXCLUDE_FILES "${RTL_DIR}/bhv/include/cv32e40p_tracer_pkg.sv")
list(REMOVE_ITEM core_INCLUDE_DIRS "${RTL_DIR}/sva")

# Compile the FPnew gitlinks used by FIVP. Resolving the old Bender version
# ranges here would select a different common_cells revision. Dependency-only
# patches leave the upstream source declarations and the checkouts untouched.
fivp_bender_manifest(cv32e40p_common_cells
    "${fpnew_rtl_SOURCE_DIR}/src/common_cells"
    PATCH "${CMAKE_CURRENT_SOURCE_DIR}/patches/common-cells-bender.patch"
    OUTPUT common_cells_sources_root)
fivp_bender_sources(common_cells
    ROOT "${common_cells_sources_root}"
    KEEP_FILES
        "${common_cells_sources_root}/src/cf_math_pkg.sv"
        "${common_cells_sources_root}/src/lzc.sv"
        "${common_cells_sources_root}/src/rr_arb_tree.sv")

fivp_bender_manifest(cv32e40p_fpu_div_sqrt_mvp
    "${fpnew_rtl_SOURCE_DIR}/src/fpu_div_sqrt_mvp"
    PATCH "${CMAKE_CURRENT_SOURCE_DIR}/patches/fpu-div-sqrt-bender.patch"
    OUTPUT fpu_div_sqrt_sources_root)
fivp_bender_sources(fpu_div_sqrt
    ROOT "${fpu_div_sqrt_sources_root}"
    EXCLUDE_FILES "${fpu_div_sqrt_sources_root}/hdl/div_sqrt_mvp_wrapper.sv")

fivp_bender_manifest(cv32e40p_fpnew "${fpnew_rtl_SOURCE_DIR}"
    PATCH "${CMAKE_CURRENT_SOURCE_DIR}/patches/fpnew-bender.patch"
    OUTPUT fpnew_sources_root)
fivp_bender_sources(fpnew
    ROOT "${fpnew_sources_root}"
    EXCLUDE_FILES "${fpnew_sources_root}/src/fpnew_fma.sv")

set(RTL_TOP_SRC "${CMAKE_CURRENT_SOURCE_DIR}/cv32e40p_top.sv" PARENT_SCOPE)
set(RTL_SRCS
    ${common_cells_SRCS}
    ${fpu_div_sqrt_SRCS}
    ${fpnew_SRCS}
    ${core_SRCS}
    PARENT_SCOPE)
set(RTL_INCLUDE_DIRS
    ${core_INCLUDE_DIRS}
    ${common_cells_INCLUDE_DIRS}
    ${fpu_div_sqrt_INCLUDE_DIRS}
    ${fpnew_INCLUDE_DIRS})
list(REMOVE_DUPLICATES RTL_INCLUDE_DIRS)
set(RTL_INCLUDE_DIRS ${RTL_INCLUDE_DIRS} PARENT_SCOPE)

option(FIVP_CV32E40P_FPU "Enable the CV32E40P floating-point unit (master RV32 test configuration)" OFF)
if(FIVP_CV32E40P_FPU)
    set(CV32E40P_FPU_ARG -GFPU=1)
else()
    set(CV32E40P_FPU_ARG -GFPU=0)
endif()

set(VERILATE_ARGS
    ${common_cells_DEFINES}
    ${fpu_div_sqrt_DEFINES}
    ${fpnew_DEFINES}
    ${core_DEFINES}
    ${CV32E40P_FPU_ARG}
    -sv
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
   # --debug
    --savable
    PARENT_SCOPE
)
