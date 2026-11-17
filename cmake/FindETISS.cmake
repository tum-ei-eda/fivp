# SPDX-License-Identifier: Apache-2.0
# Copyright 2022 Chair of EDA, Technical University of Munich

# - Try to find ETISS
# Once done, this will define
#
#  ETISS_FOUND
#  ETISS_INCLUDE_DIRS
#  ETISS_LIBRARIES
#
# and the following imported targets:
#
#  ETISS::etiss - The etiss library

# Preserve the caller's explicit package path; ETISS_HOME remains a legacy hint.
if(NOT ETISS_PREFIX)
    set(ETISS_PREFIX "$ENV{ETISS_HOME}")
endif()
if(NOT ETISS_DIR AND ETISS_PREFIX)
    set(ETISS_DIR "${ETISS_PREFIX}/lib/CMake/ETISS")
endif()
set(ETISS_DISABLE_COMPILERFLAGS ON)
# lib/CMakeLists.txt can build the patched Bender dependency if no package is installed.
find_package(ETISS CONFIG QUIET)

if(ETISS_FOUND)
    find_library(ETISS_LIBRARY
        NAMES ETISS
        HINTS ${ETISS_LIB_DIR}
    )
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(ETISS
    CONFIG_MODE
    REQUIRED_VARS ETISS_LIBRARY ETISS_INCLUDE_DIRS ETISS_LIBRARIES
)

if(ETISS_FOUND)
    # The package exports its third-party headers and ABI-sensitive definitions.
    if(NOT TARGET ETISS)
        add_library(ETISS INTERFACE IMPORTED GLOBAL)
        set_target_properties(ETISS PROPERTIES
            INTERFACE_INCLUDE_DIRECTORIES "${ETISS_INCLUDE_DIRS}"
            INTERFACE_COMPILE_DEFINITIONS "${ETISS_COMPILE_DEFINITIONS}"
            INTERFACE_LINK_LIBRARIES "${ETISS_LIBRARIES}"
        )
    endif()
    if(NOT TARGET ETISS::etiss)
        add_library(ETISS::etiss ALIAS ETISS)
    endif()
endif()
