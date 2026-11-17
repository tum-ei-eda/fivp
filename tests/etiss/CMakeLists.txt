# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Chair of EDA, Technical University of Munich

cmake_minimum_required(VERSION 3.15)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(fivp_etiss_regression LANGUAGES CXX)
    list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../../cmake")
    find_package(ETISS REQUIRED)
    enable_testing()
endif()

add_executable(fivp_etiss_regression runtime.cpp)
target_compile_features(fivp_etiss_regression PRIVATE cxx_std_17)
target_include_directories(fivp_etiss_regression PRIVATE ${ETISS_INCLUDE_DIRS})
target_compile_definitions(fivp_etiss_regression PRIVATE ${ETISS_COMPILE_DEFINITIONS})
target_link_libraries(fivp_etiss_regression PRIVATE ETISS::etiss)
if(TARGET RV32IMACFD)
    add_dependencies(fivp_etiss_regression RV32IMACFD)
endif()
if(TARGET TCCJIT)
    add_dependencies(fivp_etiss_regression TCCJIT)
endif()

find_package(Python3 COMPONENTS Interpreter REQUIRED)
find_program(FIVP_ETISS_TEST_CLANG NAMES clang)
if(NOT FIVP_ETISS_TEST_CLANG)
    message(FATAL_ERROR "ETISS instruction tests require Clang with RISC-V and LLD support")
endif()
add_test(NAME fivp::etiss::rv32_isa_and_traps
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/run.py
        --binary $<TARGET_FILE:fivp_etiss_regression>
        --clang ${FIVP_ETISS_TEST_CLANG}
        --output ${CMAKE_CURRENT_BINARY_DIR}/results)
set_tests_properties(fivp::etiss::rv32_isa_and_traps PROPERTIES TIMEOUT 120)
