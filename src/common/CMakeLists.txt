# SPDX-License-Identifier: Apache-2.0
# Copyright 2022 Chair of EDA, Technical University of Munich

set(SRCS
    fivpcore.cpp
    proxyfabric.cpp

#    pi/signalcapture.cpp

    plugin/plugin.cpp
    plugin/runtime.cpp
    plugin/cv32_rtltrace.cpp
    plugin/tlmtrace.cpp
    plugin/posixfifotrace.cpp

    #plugin/faultinject.cpp
    #plugin/faultinject_sc.cpp

    util/config.cpp
    util/frontend.cpp
    util/runtime_arguments.cpp
    util/utility.cpp
    util/logging.cpp
    util/h5_helper.cpp

    multilevel/cpu_mux_base.cpp
    multilevel/cpu_mux_behavior.cpp
    multilevel/switch_system.cpp
    multilevel/mask_reference.cpp
    multilevel/iss_terminate.cpp

    vp/isscpu.cpp
    vp/soc.cpp
    vp/vp.cpp

    dhash/dhash.cpp
    dhash/h5_dhash.cpp
    dhash/dhash_client.cpp
    dhash/dhash_tcp.cpp

    diff/diff_io.cpp

    runtime/runtime.cpp
    runtime/runtime_states.cpp
)

set(PUBLIC_INCS
    ${PROJECT_SOURCE_DIR}/include/common
)

set(SRCS
    ${SRCS}
)
message("common/ VERILATOR_INCLUDE_DIRECTORY: ${VERILATOR_INCLUDE_DIRECTORY}")
set(PUBLIC_INCS
    ${PUBLIC_INCS}
    ${VERILATOR_INCLUDE_DIRECTORY}
    ${VERILATOR_INCLUDE_DIRECTORY}/vltstd
)

add_library(${PROJECT_NAME}-signalcapture SHARED # must be shared
    pi/signalcapture.cpp
)

target_include_directories(${PROJECT_NAME}-signalcapture PUBLIC
    ${PUBLIC_INCS}
)

add_library(${PROJECT_NAME}-common
    ${SRCS}
)

if(VP STREQUAL "cv32e40s" OR VP STREQUAL "uquintus")
    # These cores supply architectural state through DPI instead of legacy captures.
    target_compile_definitions(${PROJECT_NAME}-common PUBLIC FIVP_DPI_REGISTER_READS)
endif()
if(VP STREQUAL "uquintus")
    target_compile_definitions(${PROJECT_NAME}-common PUBLIC FIVP_DPI_PRIVILEGE_ACCESS)
endif()

target_link_libraries(${PROJECT_NAME}-common PUBLIC
    fivp-build-profile
    ${PROJECT_NAME}-signalcapture
    #HDF5::hdf5
    #hdf5
    hdf5-static hdf5_tools-static hdf5_hl-static hdf5_cpp-static hdf5_hl_cpp-static
    #h5cpp
)

target_include_directories(${PROJECT_NAME}-common PUBLIC
    ${PUBLIC_INCS}
)

################################################################################
# Generate targetdictionary.hpp from specified vrtlmod
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/targetdictionary.hpp
    DEPENDS ${VRTLMOD}
    COMMAND ${VRTLMOD} --print-td > ${CMAKE_CURRENT_BINARY_DIR}/targetdictionary.hpp
    COMMENT "executing vrtlmod: .. ${VRTLMOD} --print-td > ${CMAKE_CURRENT_BINARY_DIR}/targetdictionary.hpp"
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
)
add_custom_target(generate_header DEPENDS
    ${CMAKE_CURRENT_BINARY_DIR}/targetdictionary.hpp
)
add_dependencies(${PROJECT_NAME}-common generate_header)
target_include_directories(${PROJECT_NAME}-common PUBLIC
    ${CMAKE_CURRENT_BINARY_DIR}/
)
################################################################################

target_link_libraries(${PROJECT_NAME}-common PRIVATE
    etiss-sc
    scc
    vpvper_pulpino
)
target_link_libraries(${PROJECT_NAME}-common PUBLIC
    Boost::serialization
    Boost::program_options
    ETISS::etiss
)
target_link_libraries(${PROJECT_NAME}-common PRIVATE
    Boost::filesystem
    Boost::log_setup
    Boost::log
    Boost::thread
    Boost::iostreams
)

if (${CMAKE_BUILD_TYPE} STREQUAL "Debug")
    target_compile_definitions(${PROJECT_NAME}-common PUBLIC -DDEBUG)
endif()

find_package(PythonLibs 3.8 REQUIRED)
add_library(fivp_types MODULE
    util/types_python.cpp
)
set_target_properties(fivp_types PROPERTIES PREFIX "")
target_link_libraries(fivp_types PUBLIC
    ${FIVP_BOOST_PYTHON_TARGET}
    ${PYTHON_LIBRARIES}
)
target_link_libraries(fivp_types PRIVATE
    fivp-common
)
target_include_directories(fivp_types PRIVATE
    ${PYTHON_INCLUDE_DIRS}
)

add_executable(dhash_server
    dhash/dhash_server.cpp
)
target_link_libraries(dhash_server PUBLIC
    ${PROJECT_NAME}-common
)
