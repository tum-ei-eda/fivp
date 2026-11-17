# SPDX-License-Identifier: Apache-2.0
# Copyright 2022 Chair of EDA, Technical University of Munich

cmake_minimum_required(VERSION 3.15 FATAL_ERROR)
fivp_dependency_path(cv32e40s cv32e40s_rtl_SOURCE_DIR ROOT "${CMAKE_CURRENT_SOURCE_DIR}")

set(RTL_DIR ${cv32e40s_rtl_SOURCE_DIR})
set(RTL_DIR ${RTL_DIR} PARENT_SCOPE)
set(TOP_NAME cv32e40s PARENT_SCOPE)
message("RTL_DIR: ${RTL_DIR}")

include("${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/FivpRtlSources.cmake")

# This revision has no Bender.yml. Import its maintained upstream flist and
# retain FIVP's wrapper, which supplies the integration-specific interfaces.
set(core_sources_root "${CMAKE_CURRENT_BINARY_DIR}/core-sources")
file(MAKE_DIRECTORY "${core_sources_root}")
configure_file(Sources.yml.in "${core_sources_root}/Bender.yml" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${RTL_DIR}/cv32e40s_manifest.flist")
fivp_bender_sources(core
    ROOT "${core_sources_root}"
    ENV "DESIGN_RTL_DIR=${RTL_DIR}/rtl"
    EXCLUDE_FILES
        "${RTL_DIR}/bhv/include/cv32e40s_rvfi_pkg.sv"
        "${RTL_DIR}/bhv/cv32e40s_wrapper.sv"
        "${RTL_DIR}/bhv/cv32e40s_rvfi_instr_obi.sv"
        "${RTL_DIR}/bhv/cv32e40s_rvfi_data_obi.sv"
        "${RTL_DIR}/bhv/cv32e40s_rvfi.sv"
        "${RTL_DIR}/bhv/rvfi_sim_trace.sv")
list(REMOVE_ITEM core_INCLUDE_DIRS "${RTL_DIR}/sva")

set(RTL_SRCS
    ${core_SRCS}
    "${CMAKE_CURRENT_SOURCE_DIR}/cv32e40s_top.sv"
    "${CMAKE_CURRENT_SOURCE_DIR}/cv32e40s_wrapper.sv"
    PARENT_SCOPE)
set(RTL_INCLUDE_DIRS ${core_INCLUDE_DIRS} PARENT_SCOPE)

set(VERILATE_ARGS
    ${core_DEFINES}
    +define+COREV_ASSERT_OFF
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
