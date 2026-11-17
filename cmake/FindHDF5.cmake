# SPDX-License-Identifier: Apache-2.0
# Copyright 2023 Chair of EDA, Technical University of Munich

find_library(hdf5
    NAMES hdf5 hdf5_cpp
    PATHS ${HDF5_DIR} ${HDF5_HOME} ${HDF5_PREFIX}
    PATH_SUFFIXES lib
)

if(NOT hdf5)
    message(FATAL_ERROR
        ": HDF5 libraries not found. Please set HDF5_DIR to its install location"
    )
endif()

find_library(hdf5_cpp
    NAMES hdf5_cpp
    PATHS ${HDF5_DIR} ${HDF5_HOME} ${HDF5_PREFIX}
    PATH_SUFFIXES lib
)

if(NOT hdf5_cpp)
    message(FATAL_ERROR
        ": HDF5 libraries not found. Please set HDF5_DIR to its install location"
    )
endif()

find_library(hdf5_hl
    NAMES hdf5_hl
    PATHS ${HDF5_DIR} ${HDF5_HOME} ${HDF5_PREFIX}
    PATH_SUFFIXES lib
)

if(NOT hdf5_hl)
    message(FATAL_ERROR
        ": HDF5 libraries not found. Please set HDF5_DIR to its install location"
    )
endif()

get_filename_component(hdf5_LIB_PATH ${hdf5} DIRECTORY)
message(INFO
    ": HDF5 libraries found: ${hdf5_LIB_PATH}."
)

find_path(hdf5_INCLUDE_DIR
    NAMES hdf5.h H5Cpp.h
    PATHS ${hdf5_LIB_PATH}/.. ${HDF5_DIR} ${HDF5_HOME} ${HDF5_PREFIX}
    PATH_SUFFIXES include
)

message(INFO
    " hdf5_INCLUDE_DIR: ${hdf5_INCLUDE_DIR}"
)

SET(HDF5_FOUND TRUE)
SET(HDF5_INCLUDE_DIRS ${hdf5_INCLUDE_DIR} )
SET(HDF5_LIBRARIES ${hdf5} ${hdf5_cpp} ${hdf5_hl})

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(HDF5
    FOUND_VAR HDF5_FOUND
    REQUIRED_VARS HDF5_INCLUDE_DIRS HDF5_LIBRARIES
)

if (NOT TARGET HDF5::hdf5)
    add_library(HDF5::hdf5 INTERFACE IMPORTED)
    set_target_properties(HDF5::hdf5 PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${HDF5_INCLUDE_DIRS}"
        INTERFACE_LINK_LIBRARIES "${HDF5_LIBRARIES}"
    )
endif()
