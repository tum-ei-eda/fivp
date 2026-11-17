# SPDX-License-Identifier: Apache-2.0
# Copyright 2022 Chair of EDA, Technical University of Munich

####################################################################################################
# cmake project settings
cmake_minimum_required(VERSION 3.24)
if(POLICY CMP0144)
    cmake_policy(SET CMP0144 NEW)
endif()
list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)
list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_BINARY_DIR})
list(APPEND CMAKE_PREFIX_PATH ${CMAKE_CURRENT_BINARY_DIR})

project(fivp)

set(BUILD_SHARED_LIBS OFF) # faster, harder, backtracable ...
####################################################################################################
# cmake project settings
option(BUILD_TESTING "Enable Tests" On)
include(CTest)

if(NOT CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD 17)
    message(WARNING "CMAKE_CXX_STANDARD not set. Default to ${CMAKE_CXX_STANDARD}")
endif()

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Release")
    message(WARNING "CMAKE_BUILD_TYPE not set. Default to ${CMAKE_BUILD_TYPE}")
endif()
####################################################################################################

####################################################################################################
# cmake project settings
option (FORCE_COLORED_OUTPUT "Always produce ANSI-colored output (GNU/Clang only)." True)
if (${FORCE_COLORED_OUTPUT})
    if ("${CMAKE_CXX_COMPILER_ID}" STREQUAL "GNU")
        add_compile_options (-fdiagnostics-color=always)
    elseif ("${CMAKE_CXX_COMPILER_ID}" STREQUAL "Clang")
        add_compile_options (-fcolor-diagnostics)
    endif()
endif()

if(NOT NO_PERF_MEASUREMENT)
    add_compile_definitions (PERF_MEASUREMENT)
endif()
# Select a complete DATE25 profile before discovering heavyweight dependencies.
include(FivpModes)
set(MODE "${MODE}" CACHE STRING "DATE25 execution profile")
set_property(CACHE MODE PROPERTY STRINGS ${FIVP_SUPPORTED_MODES})
fivp_resolve_mode("${MODE}" "${VP}")
add_library(fivp-build-profile INTERFACE)
target_compile_definitions(fivp-build-profile INTERFACE ${FIVP_MODE_DEFINITIONS}
    FIVP_BUILD_MODE="${MODE}"
    FIVP_DEFAULT_BOOT="${FIVP_DEFAULT_BOOT}"
    FIVP_DEFAULT_CONVERGE="${FIVP_DEFAULT_CONVERGE}")
message(STATUS "FIVP profile: ${MODE}; VP=${VP}; boot=${FIVP_DEFAULT_BOOT}; converge=${FIVP_DEFAULT_CONVERGE}")
message(STATUS "FIVP profile definitions: ${FIVP_MODE_DEFINITIONS}")

# Bender owns source revisions; CMake exports sources and applies required patches.
include(FivpDependencies)
fivp_dependency_path(scc FIVP_SCC_SOURCE_DIR)
fivp_dependency_path(etiss-sc FIVP_ETISS_SC_SOURCE_DIR)
fivp_patch_dependency(etiss-sc "${FIVP_ETISS_SC_SOURCE_DIR}"
    "${PROJECT_SOURCE_DIR}/lib/patches/etiss-sc.patch" FIVP_ETISS_SC_PATCHED_DIR)
list(APPEND CMAKE_MODULE_PATH
    "${FIVP_SCC_SOURCE_DIR}/cmake"
    "${FIVP_ETISS_SC_PATCHED_DIR}/cmake")
####################################################################################################

####################################################################################################
# cmake install settings
set(CMAKE_INSTALL_LIBDIR "${CMAKE_INSTALL_PREFIX}/lib")
set(CMAKE_INSTALL_DATADIR "${CMAKE_INSTALL_PREFIX}/share")
set(CMAKE_INSTALL_INCLUDEDIR "${CMAKE_INSTALL_PREFIX}/include")
set(CMAKE_INSTALL_BINDIR "${CMAKE_INSTALL_PREFIX}/bin")
set(CMAKE_SKIP_BUILD_RPATH FALSE)
set(CMAKE_BUILD_WITH_INSTALL_RPATH FALSE)
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH TRUE)
list(FIND CMAKE_PLATFORM_IMPLICIT_LINK_DIRECTORIES "${CMAKE_INSTALL_PREFIX}/lib" isSystemDir)
if("${isSystemDir}" STREQUAL "-1")
    set(CMAKE_INSTALL_RPATH "${CMAKE_INSTALL_PREFIX}/lib")
endif("${isSystemDir}" STREQUAL "-1")
####################################################################################################

find_package(VERILATOR REQUIRED)

####################################################################################################
# cmake packages
include("${FIVP_SCC_SOURCE_DIR}/cmake/SystemCPackage.cmake")
if(NOT SystemCLanguage_DIR)
    set(SystemCLanguage_DIR "${SYSTEMC_HOME}/lib/cmake/SystemCLanguage")
endif()
#find_package(elfio REQUIRED)
#find_package(fmt REQUIRED)
#find_package(HDF5 REQUIRED)
find_package(hdf5 REQUIRED)
####################################################################################################

####################################################################################################
# project settings
####################################################################################################
if(VP STREQUAL "cva6")
    add_compile_definitions(FIVP_XLEN=64)
else()
    add_compile_definitions(FIVP_XLEN=32)
endif()
find_package(PythonLibs 3.8 REQUIRED)

set(FIVP_BOOST_MIN_VERSION 1.76)
set(_FIVP_BOOST_COMPONENTS_BASE
    program_options
    filesystem
    log_setup
    log
    thread
    iostreams
    serialization
    stacktrace_backtrace
)

set(_FIVP_BOOST_PYTHON_CANDIDATES python)
if(PYTHONLIBS_VERSION_STRING)
    string(REGEX MATCH "^[0-9]+" _FIVP_PYTHON_MAJOR "${PYTHONLIBS_VERSION_STRING}")
    string(REGEX MATCH "^[0-9]+\\.([0-9]+)" _FIVP_PYTHON_VERSION_MATCH "${PYTHONLIBS_VERSION_STRING}")
    set(_FIVP_PYTHON_MINOR "${CMAKE_MATCH_1}")
    if(_FIVP_PYTHON_MAJOR AND DEFINED _FIVP_PYTHON_MINOR AND NOT _FIVP_PYTHON_MINOR STREQUAL "")
        list(INSERT _FIVP_BOOST_PYTHON_CANDIDATES 0 "python${_FIVP_PYTHON_MAJOR}${_FIVP_PYTHON_MINOR}")
    endif()
    if(_FIVP_PYTHON_MAJOR)
        list(APPEND _FIVP_BOOST_PYTHON_CANDIDATES "python${_FIVP_PYTHON_MAJOR}")
    endif()
endif()
list(REMOVE_DUPLICATES _FIVP_BOOST_PYTHON_CANDIDATES)

if(DEFINED BOOST_ROOT AND NOT DEFINED Boost_ROOT)
    set(Boost_ROOT "${BOOST_ROOT}")
endif()

set(_FIVP_BOOST_FOUND FALSE)
set(_FIVP_BOOST_PYTHON_COMPONENT_FOUND "")
foreach(_FIVP_BOOST_PYTHON_COMPONENT IN LISTS _FIVP_BOOST_PYTHON_CANDIDATES)
    find_package(Boost ${FIVP_BOOST_MIN_VERSION} QUIET
        COMPONENTS ${_FIVP_BOOST_PYTHON_COMPONENT} ${_FIVP_BOOST_COMPONENTS_BASE}
    )
    if(Boost_FOUND)
        set(_FIVP_BOOST_FOUND TRUE)
        set(_FIVP_BOOST_PYTHON_COMPONENT_FOUND "${_FIVP_BOOST_PYTHON_COMPONENT}")
        break()
    endif()
endforeach()
if(NOT _FIVP_BOOST_FOUND)
    message(FATAL_ERROR
        "Could not find a Boost.Python component matching Python ${PYTHONLIBS_VERSION_STRING}. "
        "Tried components: ${_FIVP_BOOST_PYTHON_CANDIDATES}"
    )
endif()
set(FIVP_BOOST_PYTHON_TARGET "Boost::${_FIVP_BOOST_PYTHON_COMPONENT_FOUND}")
####################################################################################################
# cmake sub directories/projects
add_subdirectory(vrtl) # the verilated module (and FI modified)
add_subdirectory(lib)  # internal mostly common libraries
add_subdirectory(src)  # the vp specific sources
####################################################################################################

####################################################################################################
# executable
set(_EXE ${PROJECT_NAME}-${VP})
add_executable(${_EXE}
    ${ADD_SOURCES_${VP}}
)

if (${CMAKE_BUILD_TYPE} STREQUAL "Debug")
    target_compile_definitions(${_EXE} PRIVATE -DDEBUG)
endif()

set(PUBLIC_LINK_LIBRARIES ${ADD_PUBLIC_LINK_LIBRARIES_${VP}} V${TOP_NAME}_vrtlmod)
set(PUBLIC_INCLUDES ${ADD_PUBLIC_INCLUDES_${VP}} ${VERILATOR_ROOT}/include)
set(PUBLIC_DEFINITIONS ${ADD_PUBLIC_DEFINITIONS_${VP}})
set(PRIVATE_LINK_LIBRARIES ${ADD_PRIVATE_LINK_LIBRARIES_${VP}})
set(PRIVATE_INCLUDES ${ADD_PRIVATE_INCLUDES_${VP}})

target_link_libraries(${_EXE} PUBLIC
    ${PUBLIC_LINK_LIBRARIES}
    "$<LINK_GROUP:RESCAN,Boost::log_setup,Boost::log>"
)
target_link_libraries(${_EXE} PRIVATE
    ${PRIVATE_LINK_LIBRARIES}
    "$<LINK_GROUP:RESCAN,Boost::log_setup,Boost::log>"
)
target_compile_definitions(${_EXE} PUBLIC
    ${PUBLIC_DEFINITIONS}
)
target_include_directories(${_EXE} PUBLIC
    ${PUBLIC_INCLUDES}
)
target_include_directories(${_EXE} PRIVATE
    ${PRIVATE_INCLUDES}
)
####################################################################################################

########### TESTING #################
add_subdirectory(tests)

export(
    TARGETS  V${TOP_NAME}_vrtlmod fivp-signalcapture
    FILE ${PROJECT_NAME}.cmake
)

####################################################################################################
# install
install(TARGETS ${_EXE} ${ADD_LINK_LIBRARIES}
    RUNTIME DESTINATION ${CMAKE_INSTALL_PREFIX}
    LIBRARY DESTINATION ${CMAKE_INSTALL_PREFIX}/lib
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}/static
    PUBLIC_HEADER DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
####################################################################################################
