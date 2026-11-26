# SPDX-License-Identifier: Apache-2.0
# Copyright 2022 Chair of EDA, Technical University of Munich

cmake_minimum_required(VERSION 3.15 FATAL_ERROR)

####################################################################################################
# ETISS (include before etiss-sc) Try to find from given prefix first
if(NOT TARGET ETISS)
    find_package(ETISS)
    if(NOT TARGET ETISS::etiss)
        # The pinned ETISS-SC callback returns exceptions, including CPUFINISHED.
        # Configure ETISS's ABI before its own default (OFF) is introduced.
        option(ETISS_ENABLE_SYNCTIME_EXCEPTIONS
            "Enable exception-returning syncTime callbacks required by ETISS-SC." ON)
        if(NOT ETISS_ENABLE_SYNCTIME_EXCEPTIONS)
            message(FATAL_ERROR
                "FIVP's pinned ETISS-SC requires ETISS_ENABLE_SYNCTIME_EXCEPTIONS=ON. "
                "Reconfigure with -DETISS_ENABLE_SYNCTIME_EXCEPTIONS=ON; "
                "the OFF setting makes ETISS's syncTime callback incompatible.")
        endif()
        # These headers are also used by ETISS-SC/SCC's exported targets.
        set(FMT_INSTALL ON CACHE BOOL "Generate install/export targets for fmt." FORCE)
        fivp_dependency_path(etiss FIVP_ETISS_SOURCE_DIR)
        fivp_export_dependency(etiss "${FIVP_ETISS_SOURCE_DIR}" FIVP_ETISS_PREPARED_DIR)
        add_subdirectory("${FIVP_ETISS_PREPARED_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/etiss" EXCLUDE_FROM_ALL)
        # EXCLUDE_FROM_ALL omits dynamically loaded plugins unless a runtime
        # consumer depends on them. ETISS registers configured targets here.
        file(STRINGS "${CMAKE_CURRENT_BINARY_DIR}/etiss/lib/plugins/list.txt" _etiss_plugin_entries)
        add_custom_target(fivp-etiss-plugins)
        foreach(entry IN LISTS _etiss_plugin_entries)
            string(REGEX REPLACE ",.*$" "" plugin "${entry}")
            if(NOT TARGET "${plugin}")
                message(FATAL_ERROR "ETISS registered an unknown plugin target: ${plugin}")
            endif()
            add_dependencies(fivp-etiss-plugins "${plugin}")
        endforeach()
        # The pinned ETISS ELFIO only exports targets in standalone builds.
        install(TARGETS elfio EXPORT fivp-elfio-targets)
        install(EXPORT fivp-elfio-targets NAMESPACE elfio::
            DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/elfio")
        install(DIRECTORY "${FIVP_ETISS_PREPARED_DIR}/third_party/elfio/elfio/"
            DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/elfio")
        # Match the ABI definitions exported by an installed ETISS package.
        if(ETISS_ENABLE_SYNCTIME_EXCEPTIONS)
            target_compile_definitions(ETISS INTERFACE ETISS_ENABLE_SYNCTIME_EXCEPTIONS)
        endif()
        add_library(ETISS::etiss ALIAS ETISS)
    endif()
endif()

####################################################################################################
# ETISS SystemC lib
if (NOT TARGET etiss-sc)
    add_subdirectory("${FIVP_ETISS_SC_PATCHED_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/etiss-sc" EXCLUDE_FROM_ALL)
endif()
if(TARGET fivp-etiss-plugins)
    # Plugins already link ETISS, so attach this dependency to its consumer.
    add_dependencies(etiss-sc fivp-etiss-plugins)
endif()

####################################################################################################
# AXI-TLM lib (Xilinx open source)
if(VP STREQUAL "cva6")
    fivp_dependency_path(axitlm AXITLM_SRC ROOT "${PROJECT_SOURCE_DIR}/vrtl/cva6")

    add_library(axitlm INTERFACE)
    target_include_directories(axitlm INTERFACE
        ${AXITLM_SRC}
        ${AXITLM_SRC}/tests
    )

    target_link_libraries(axitlm INTERFACE
        ${SystemC_LIBRARIES}
    )

    add_library(axitlm_cc SHARED
        ${AXITLM_SRC}/tests/test-modules/memory.cc
        ${AXITLM_SRC}/trace/trace.cc
    )

    target_include_directories(axitlm_cc PUBLIC
        ${AXITLM_SRC}/
        ${AXITLM_SRC}/tests/
        ${AXITLM_SRC}/tests/test-modules/
    )

    target_link_libraries(axitlm_cc PUBLIC
        ${SystemC_LIBRARIES}
    )
endif(VP STREQUAL "cva6")
####################################################################################################
# VP-Vibes Peripherals (requires TARGET scc to be available)
if (NOT TARGET vpvper_pulpino)
    set(PULP_EXPERIMENTAL On)
    fivp_dependency_path(vpvper FIVP_VPVPER_SOURCE_DIR)
    fivp_patch_dependency(vpvper "${FIVP_VPVPER_SOURCE_DIR}"
        "${PROJECT_SOURCE_DIR}/lib/patches/vpvper-uart.patch" FIVP_VPVPER_PATCHED_DIR)
    add_subdirectory("${FIVP_VPVPER_PATCHED_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/vpvper" EXCLUDE_FROM_ALL)
endif()
