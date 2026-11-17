# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Chair of EDA, Technical University of Munich

# Prepare ETISS for a standalone install without configuring a simulator.
cmake_minimum_required(VERSION 3.19)
if(NOT FIVP_DEPENDENCY_BUILD_DIR)
    message(FATAL_ERROR "Set FIVP_DEPENDENCY_BUILD_DIR to the build directory for prepared sources.")
endif()
get_filename_component(PROJECT_BINARY_DIR "${FIVP_DEPENDENCY_BUILD_DIR}" ABSOLUTE)
include("${CMAKE_CURRENT_LIST_DIR}/FivpDependencies.cmake")
foreach(package etiss etiss-sc)
    fivp_dependency_path("${package}" source)
    if(package STREQUAL "etiss")
        fivp_export_dependency("${package}" "${source}" prepared)
    else()
        fivp_patch_dependency("${package}" "${source}"
            "${FIVP_DEPENDENCY_ROOT}/lib/patches/${package}.patch" prepared)
    endif()
    message(STATUS "Prepared ${package}: ${prepared}")
endforeach()
