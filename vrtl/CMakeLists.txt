# SPDX-License-Identifier: Apache-2.0
# Copyright 2022 Chair of EDA, Technical University of Munich

cmake_minimum_required(VERSION 3.15 FATAL_ERROR)
set(VRTL_NAME ${VP}) #set(TOP_NAME ...) #from PARENT_SCOPE

find_package(VERILATOR REQUIRED)
# rtl sources: set RTL_SOURCES, RTL_INCLUDE_DIRS, and VERILATE_ARGS in PARENT_SCOPE:
if(USE_YOSYS_)
    add_subdirectory(${VRTL_NAME}_structural)
else()
    add_subdirectory(${VRTL_NAME})
endif()
message(${RTL_SRCS})

project(V${TOP_NAME})
set(TOP_NAME ${TOP_NAME} PARENT_SCOPE)

if(USE_YOSYS)
    # use SV2V to convert all SystemVerilog Files, then use Yosys to synth netlist verilog
    find_program(SV2V sv2v PATHS ${SV2V_DIR} REQUIRED)
    find_program(YOSYS yosys PATHS ${YOSYS_DIR} PATH_SUFFIXES bin REQUIRED)

    string(REPLACE ";" " " SV2V_RTL_SRCS "${RTL_SRCS}")
    list(TRANSFORM RTL_INCLUDE_DIRS PREPEND "-I" OUTPUT_VARIABLE SV2V_INCLUDE_DIRS)
    string(REPLACE ";" " " SV2V_INCLUDE_DIRS "${SV2V_INCLUDE_DIRS}")

    set(SV2V_OUT_VERILOG ${PROJECT_NAME}_sv2v.v)
    set(YOSYS_READ_COMMAND "read_verilog -sv ${CMAKE_CURRENT_BINARY_DIR}/${SV2V_OUT_VERILOG}")
    set(YOSYS_READ_COMMAND "${YOSYS_READ_COMMAND}\n read_verilog -sv ${RTL_TOP_SRC}")
    set(YOSYS_TOP_LEVEL ${TOP_NAME})
    set(YOSYS_OUT_VERILOG ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}_yosys.v)
    configure_file(yosys_synth.ys.in ${CMAKE_CURRENT_BINARY_DIR}/yosys_synth.ys @ONLY)

    execute_process(
        COMMAND "${SV2V} ${SV2V_RTL_SRCS} ${SV2V_INCLUDE_DIRS} --top=cv32e40p_wrapper --write=${CMAKE_CURRENT_BINARY_DIR}/${SV2V_OUT_VERILOG}"
        COMMAND "${YOSYS} ${CMAKE_CURRENT_BINARY_DIR}/yosys_synth.ys"
        COMMAND_ECHO STDOUT
    )

    set(RTL_SRCS ${YOSYS_OUT_VERILOG})
endif()


file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/null.cpp "")

add_library(${PROJECT_NAME} OBJECT # OBJECT because we really do not need it
    ${CMAKE_CURRENT_BINARY_DIR}/null.cpp
)

vrtlmod_verilate(${PROJECT_NAME}
    PREFIX V${TOP_NAME}
    TOP_MODULE ${TOP_NAME}
    SYSTEMC
    INCLUDE_DIRS ${RTL_INCLUDE_DIRS}
    DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/${VRTL_NAME}/obj_dir
    VERILATOR_ARGS ${VERILATE_ARGS} +define+VRTLFI
    SOURCES ${RTL_SRCS} ${RTL_TOP_SRC}
)

target_link_libraries(${PROJECT_NAME} PUBLIC
    ${SystemC_LIBRARIES}
)
target_link_libraries(${PROJECT_NAME} PRIVATE
    fivp-signalcapture # fivp-signalcapture #defines imported dpi functions
)

get_target_property(SYSTEMC_INCLUDE_DIRS SystemC::systemc INTERFACE_INCLUDE_DIRECTORIES)

# Verilator may declare implementation files before writing them. Use its
# source inventory, adding existing model headers for vRTLmod's analysis.
# Runtime sources belong in the final library, not the instrumentation inputs.
set(VRTL_DIR ${VP}/obj_dir)
set(VRTLMOD_OUT_DIR "${VRTL_DIR}/vrtlmod/")
get_target_property(verilated_sources ${PROJECT_NAME} SOURCES)
set(VERILATOR_RUNTIME_SOURCES ${verilated_sources})
list(FILTER VERILATOR_RUNTIME_SOURCES INCLUDE REGEX "/verilated[^/]*[.]cpp$")
file(GLOB CC_SOURCES LIST_DIRECTORIES false
    "${CMAKE_CURRENT_BINARY_DIR}/${VRTL_DIR}/*.h"
    "${CMAKE_CURRENT_BINARY_DIR}/${VRTL_DIR}/*.hpp")
foreach(source IN LISTS verilated_sources)
    string(FIND "${source}" "${CMAKE_CURRENT_BINARY_DIR}/${VRTL_DIR}/" model_prefix)
    if(model_prefix EQUAL 0 AND source MATCHES "[.](cpp|cc|h|hpp)$")
        list(APPEND CC_SOURCES "${source}")
    endif()
endforeach()
list(REMOVE_DUPLICATES CC_SOURCES)
set(VRTLMOD_OUTSOURCES ${CC_SOURCES})
list(TRANSFORM VRTLMOD_OUTSOURCES REPLACE "/${VRTL_DIR}/" "/${VRTLMOD_OUT_DIR}/")

# Keep explicit CMake selection ahead of the environment and stale package or
# executable cache entries. vrtlmod's installed helper also reads this root.
if(NOT VRTLMOD_ROOT AND NOT "$ENV{VRTLMOD_ROOT}" STREQUAL "")
    set(VRTLMOD_ROOT "$ENV{VRTLMOD_ROOT}")
endif()
if(VRTLMOD_ROOT)
    set(VRTLMOD_ROOT "${VRTLMOD_ROOT}" CACHE PATH "Selected vrtlmod installation" FORCE)
    unset(vrtlmod_DIR CACHE)
    unset(vrtlmod_DIR)
    unset(VRTLMOD CACHE)
    unset(VRTLMOD)
    find_package(vrtlmod CONFIG REQUIRED PATHS "${VRTLMOD_ROOT}" NO_DEFAULT_PATH)
else()
    find_package(vrtlmod CONFIG REQUIRED)
endif()

set(vrtlmod_api_gensrcs
    ${CMAKE_CURRENT_BINARY_DIR}/${VRTLMOD_OUT_DIR}/${PROJECT_NAME}_vrtlmodapi.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/${VRTLMOD_OUT_DIR}/${PROJECT_NAME}_vrtlmod_diffapi_compare.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/${VRTLMOD_OUT_DIR}/${PROJECT_NAME}_vrtlmod_diffapi_compare_fast.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/${VRTLMOD_OUT_DIR}/${PROJECT_NAME}_vrtlmod_diffapi_compute.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/${VRTLMOD_OUT_DIR}/${PROJECT_NAME}_vrtlmod_diffapi.cpp
)

# Always retain the build rule across reconfiguration, including when its
# outputs already exist. Missing headers must regenerate with the model/API.
vrtlmod(
    SOURCES ${CC_SOURCES}
    OUTPUT ${VRTLMOD_OUTSOURCES} ${vrtlmod_api_gensrcs}
        ${CMAKE_CURRENT_BINARY_DIR}/${VRTLMOD_OUT_DIR}/${PROJECT_NAME}_vrtlmodapi.hpp
        ${CMAKE_CURRENT_BINARY_DIR}/${VRTLMOD_OUT_DIR}/${PROJECT_NAME}_vrtlmod_diffapi.hpp
        ${CMAKE_CURRENT_BINARY_DIR}/${VRTLMOD_OUT_DIR}/targetdictionary.hpp
    SYSTEMC
    OUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/${VRTLMOD_OUT_DIR}
    WHITELIST_XML ${WHITELIST_XML}
    INCLUDE_DIRS ${CMAKE_CURRENT_BINARY_DIR}/${VRTL_DIR}/
        ${VERILATOR_INCLUDE_DIRECTORY} ${VERILATOR_INCLUDE_DIRECTORY}/vltstd
    SYSTEMC_INCLUDE_DIRS ${SYSTEMC_INCLUDE_DIRS}
)

# The installed helper omits whitelist and invocation changes from its input
# dependencies. A content-stable copy also handles argument changes with Make
# without re-instrumenting after every unchanged CMake configuration.
file(READ "${CMAKE_CURRENT_BINARY_DIR}/vrtlmod-args.txt" vrtlmod_command)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/vrtlmod-command.txt" CONTENT "${vrtlmod_command}")
list(GET VRTLMOD_OUTSOURCES 0 vrtlmod_primary_output)
add_custom_command(OUTPUT "${vrtlmod_primary_output}" APPEND
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/vrtlmod-command.txt" ${WHITELIST_XML}
)

add_library(${PROJECT_NAME}_vrtlmod
    ${CMAKE_CURRENT_BINARY_DIR}/null.cpp
    ${VRTLMOD_OUTSOURCES}
    ${VERILATOR_RUNTIME_SOURCES}
    ${vrtlmod_api_gensrcs}
)
target_link_libraries(${PROJECT_NAME}_vrtlmod PUBLIC
    ${SystemC_LIBRARIES}
    ${VERILATOR_MT_CFLAGS}
)
target_link_libraries(${PROJECT_NAME}_vrtlmod PRIVATE
    fivp-signalcapture
    # fivp-signalcapture #defines imported dpi functions. Alternative fivp-common
    # would work too, but pollute this library with ETISS, SCC, SystemC, etc.
)

set_property(TARGET ${PROJECT_NAME}_vrtlmod PROPERTY POSITION_INDEPENDENT_CODE ON)

target_include_directories(${PROJECT_NAME}_vrtlmod PUBLIC
    ${VERILATOR_INCLUDE_DIRECTORY}
    ${VERILATOR_INCLUDE_DIRECTORY}/vltstd
    ${CMAKE_CURRENT_BINARY_DIR}/${VRTLMOD_OUT_DIR}
)
message("VRTL_SRCS after vrtlmod: ${VRTLMOD_OUTSOURCES}")


# target dictionary python module through boost::python
message("TOP_NAME=${TOP_NAME}")
find_package(PythonLibs 3.8 REQUIRED)
configure_file(td_module.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/td_module.cpp @ONLY)
add_library(td_module MODULE
    ${CMAKE_CURRENT_BINARY_DIR}/td_module.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/null.cpp
)
set_target_properties(td_module PROPERTIES PREFIX "")

target_link_libraries(td_module PUBLIC
    ${FIVP_BOOST_PYTHON_TARGET}
    ${PUBLIC_LINK_LIBRARIES}
    ${PYTHON_LIBRARIES}
    ${PROJECT_NAME}_vrtlmod
    #betterenums
)
target_include_directories(td_module PRIVATE
    ${PYTHON_INCLUDE_DIRS}
    #${VERILATOR_INCLUDE_DIRS}
)

if(TEST_BUILD)
    add_executable( SC_TEST
        ${VRTL_NAME}/sc_test.cpp
    )

    target_link_libraries(SC_TEST
        ${PROJECT_NAME}
    )

    target_include_directories(SC_TEST PUBLIC
        ${CMAKE_CURRENT_BINARY_DIR}/${VRTL_DIR}/
    )
    add_executable( SC_TEST_VRTLMOD
        ${VRTL_NAME}/sc_test_vrtlmod.cpp
    )

    target_link_libraries(SC_TEST_VRTLMOD
        ${PROJECT_NAME}_vrtlmod
    )

    target_include_directories(SC_TEST_VRTLMOD PUBLIC
        ${CMAKE_CURRENT_BINARY_DIR}/${VRTLMOD_OUT_DIR}
    )
endif(TEST_BUILD)
