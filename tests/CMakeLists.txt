# SPDX-License-Identifier: Apache-2.0
# Copyright 2023 Chair of EDA, Technical University of Munich

if(BUILD_TESTING)
    add_executable(uart_empty_read uart_empty_read.cpp)
    target_link_libraries(uart_empty_read PRIVATE vpvper_pulpino)
    target_compile_options(uart_empty_read PRIVATE -UNDEBUG)
    add_test(NAME fivp::common::uart_empty_read COMMAND uart_empty_read)
    set_tests_properties(fivp::common::uart_empty_read PROPERTIES TIMEOUT 15)

    if(TARGET fivp-etiss-plugins)
        get_target_property(_etiss_plugins fivp-etiss-plugins MANUALLY_ADDED_DEPENDENCIES)
        add_executable(etiss_plugins etiss_plugins.cpp)
        target_link_libraries(etiss_plugins PRIVATE ETISS::etiss)
        # Use the production consumer dependency, not explicit plugin targets.
        add_dependencies(etiss_plugins etiss-sc)
        add_test(NAME fivp::common::etiss_plugins COMMAND etiss_plugins ${_etiss_plugins})
        set_tests_properties(fivp::common::etiss_plugins PROPERTIES TIMEOUT 15)
    endif()

    # Check the parser in both assertion modes without initializing a simulator.
    foreach(target runtime_arguments runtime_arguments_ndebug)
        add_executable(${target} runtime_arguments.cpp
            ${PROJECT_SOURCE_DIR}/src/common/util/runtime_arguments.cpp)
        target_include_directories(${target} PRIVATE ${PROJECT_SOURCE_DIR}/include/common)
        target_link_libraries(${target} PRIVATE Boost::program_options)
        add_test(NAME fivp::common::${target} COMMAND ${target})
        set_tests_properties(fivp::common::${target} PROPERTIES TIMEOUT 15)
    endforeach()
    target_compile_options(runtime_arguments PRIVATE -UNDEBUG)
    target_compile_definitions(runtime_arguments_ndebug PRIVATE NDEBUG)

    add_test(NAME fivp::common::frontend_arguments
        COMMAND ${CMAKE_COMMAND}
            -DFIVP_EXE=$<TARGET_FILE:${PROJECT_NAME}-${VP}>
            -DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/frontend-arguments
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_frontend_arguments.cmake)
    set_tests_properties(fivp::common::frontend_arguments PROPERTIES TIMEOUT 60)

    link_libraries(fivp-build-profile)

    add_test(NAME fivp::common::build_modes
        COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/test_build_modes.cmake)
    set_tests_properties(fivp::common::build_modes PROPERTIES TIMEOUT 15)

    add_test(NAME fivp::common::dependencies
        COMMAND ${CMAKE_COMMAND}
            -DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/dependencies
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_dependencies.cmake)
    set_tests_properties(fivp::common::dependencies PROPERTIES TIMEOUT 120)

    add_test(NAME fivp::common::rtl_sources
        COMMAND ${CMAKE_COMMAND}
            -DFIVP_BENDER_EXECUTABLE=${FIVP_BENDER_EXECUTABLE}
            -DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/rtl-sources
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_rtl_sources.cmake)
    set_tests_properties(fivp::common::rtl_sources PROPERTIES TIMEOUT 120)

    # Exercise checkpoint boot ordering and the real two-delta interface restore.
    foreach(target checkpoint_restore checkpoint_interface checkpoint_interface_s)
        add_executable(${target} ${target}.cpp
            ${PROJECT_SOURCE_DIR}/src/common/util/logging.cpp)
        target_include_directories(${target} PRIVATE
            ${PROJECT_SOURCE_DIR}/include/common ${ETISS_INCLUDE_DIRS})
        target_compile_options(${target} PRIVATE -UNDEBUG)
        target_link_libraries(${target} PRIVATE SystemC::systemc ETISS::etiss)
    endforeach()
    add_test(NAME fivp::common::checkpoint_restore
        COMMAND checkpoint_restore ${CMAKE_CURRENT_BINARY_DIR}/checkpoint-restore)
    add_test(NAME fivp::common::checkpoint_interface COMMAND checkpoint_interface)
    add_test(NAME fivp::common::checkpoint_interface_s COMMAND checkpoint_interface_s)
    set_tests_properties(fivp::common::checkpoint_restore fivp::common::checkpoint_interface
        fivp::common::checkpoint_interface_s
        PROPERTIES TIMEOUT 15)

    # Exercise the real register maps with controlled capture and DPI endpoints.
    # These headers no longer require a generated target dictionary or an RTL model.
    foreach(core cv32e40p cv32e40s cva6 uquintus)
        set(target register_map_${core})
        string(TOUPPER ${core} core_define)
        add_executable(${target} register_map.cpp)
        target_include_directories(${target} PRIVATE
            ${PROJECT_SOURCE_DIR}/include/${core}
            ${PROJECT_SOURCE_DIR}/include/common
            ${VERILATOR_INCLUDE_DIRECTORY}/vltstd
        )
        target_compile_definitions(${target} PRIVATE FIVP_TEST_${core_define})
        if(core STREQUAL "cv32e40s" OR core STREQUAL "uquintus")
            target_compile_definitions(${target} PRIVATE FIVP_DPI_REGISTER_READS)
        endif()
        if(core STREQUAL "uquintus")
            target_compile_definitions(${target} PRIVATE FIVP_DPI_PRIVILEGE_ACCESS)
        endif()
        target_compile_options(${target} PRIVATE -UNDEBUG)
        target_link_libraries(${target} PRIVATE SystemC::systemc)
        add_test(NAME fivp::common::${target} COMMAND ${target})
        set_tests_properties(fivp::common::${target} PROPERTIES TIMEOUT 15)
    endforeach()

    add_executable(uquintus_memory_bridge uquintus_memory_bridge.cpp)
    target_include_directories(uquintus_memory_bridge PRIVATE ${PROJECT_SOURCE_DIR}/include/uquintus)
    target_compile_options(uquintus_memory_bridge PRIVATE -UNDEBUG)
    target_link_libraries(uquintus_memory_bridge PRIVATE SystemC::systemc)
    add_test(NAME fivp::common::uquintus_memory_bridge COMMAND uquintus_memory_bridge)
    set_tests_properties(fivp::common::uquintus_memory_bridge PROPERTIES TIMEOUT 15)

    add_executable(payload payload.cpp)
    target_include_directories(payload PRIVATE ${PROJECT_SOURCE_DIR}/include/common)
    target_compile_options(payload PRIVATE -UNDEBUG)
    target_link_libraries(payload PRIVATE SystemC::systemc)
    add_test(NAME fivp::common::payload COMMAND payload)
    set_tests_properties(fivp::common::payload PROPERTIES TIMEOUT 15)

    # Exercise the real ETISS callback table and core-specific debug policies.
    add_executable(isscpu isscpu.cpp
        ${PROJECT_SOURCE_DIR}/src/common/vp/isscpu.cpp
        ${PROJECT_SOURCE_DIR}/src/common/util/logging.cpp
    )
    target_include_directories(isscpu PRIVATE
        ${PROJECT_SOURCE_DIR}/include/common
        ${ETISS_INCLUDE_DIRS}
    )
    target_compile_options(isscpu PRIVATE -UNDEBUG)
    target_link_libraries(isscpu PRIVATE etiss-sc)
    foreach(core cv32e40p cv32e40s)
        add_test(NAME fivp::common::isscpu_${core} COMMAND isscpu ${core})
        set_tests_properties(fivp::common::isscpu_${core} PROPERTIES TIMEOUT 15)
    endforeach()

    # Compare production trace adapters against fixed CSV/HDF5 data.
    foreach(core cv32e40p cv32e40s uquintus)
        set(target rtltrace_${core})
        string(TOUPPER ${core} core_define)
        if(core STREQUAL "uquintus")
            set(trace_test uquintus_rtltrace.cpp)
        else()
            set(trace_test rtltrace.cpp)
        endif()
        add_executable(${target}
            ${trace_test}
            ${PROJECT_SOURCE_DIR}/src/common/runtime/runtime.cpp
            ${PROJECT_SOURCE_DIR}/src/common/proxyfabric.cpp
            ${PROJECT_SOURCE_DIR}/src/common/plugin/plugin.cpp
            ${PROJECT_SOURCE_DIR}/src/common/plugin/cv32_rtltrace.cpp
            ${PROJECT_SOURCE_DIR}/src/common/util/config.cpp
            ${PROJECT_SOURCE_DIR}/src/common/util/utility.cpp
            ${PROJECT_SOURCE_DIR}/src/common/util/h5_helper.cpp
            ${PROJECT_SOURCE_DIR}/src/common/util/logging.cpp
            ${PROJECT_SOURCE_DIR}/src/common/pi/signalcapture.cpp
            ${PROJECT_SOURCE_DIR}/src/${core}/pf/plugin/rtltrace.cpp
        )
        # utility.cpp needs the target dictionary header, but no RTL model.
        add_dependencies(${target} generate_header)
        target_include_directories(${target} PRIVATE
            ${PROJECT_SOURCE_DIR}/include/${core}
            ${PROJECT_SOURCE_DIR}/include/common
            ${PROJECT_BINARY_DIR}/src/common
            ${ETISS_INCLUDE_DIRS}
            ${VERILATOR_INCLUDE_DIRECTORY}
            ${VERILATOR_INCLUDE_DIRECTORY}/vltstd
        )
        target_compile_definitions(${target} PRIVATE FIVP_TEST_${core_define})
        target_compile_options(${target} PRIVATE -UNDEBUG -UPERF_MEASUREMENT)
        target_link_libraries(${target} PRIVATE
            SystemC::systemc ETISS::etiss
            Boost::log_setup Boost::log Boost::thread Boost::filesystem
            hdf5_cpp-static hdf5-static
        )
        add_test(NAME fivp::common::${target}
            COMMAND ${target} ${CMAKE_CURRENT_BINARY_DIR}/${target}.h5)
        set_tests_properties(fivp::common::${target} PROPERTIES TIMEOUT 15)
    endforeach()

    # Build each real adapter independently of the selected VP and generated RTL.
    foreach(core cv32e40p cv32e40s cva6 uquintus)
        set(target runtime_monitor_${core})
        string(TOUPPER ${core} core_define)
        add_executable(${target}
            runtime_monitor.cpp
            ${PROJECT_SOURCE_DIR}/src/common/plugin/plugin.cpp
            ${PROJECT_SOURCE_DIR}/src/common/plugin/runtime.cpp
            ${PROJECT_SOURCE_DIR}/src/common/util/config.cpp
            ${PROJECT_SOURCE_DIR}/src/common/pi/signalcapture.cpp
            ${PROJECT_SOURCE_DIR}/src/${core}/pf/plugin/runtime.cpp
        )
        target_include_directories(${target} PRIVATE
            ${PROJECT_SOURCE_DIR}/include/${core}
            ${PROJECT_SOURCE_DIR}/include/common
            ${ETISS_INCLUDE_DIRS}
        )
        target_compile_definitions(${target} PRIVATE FIVP_TEST_${core_define})
        target_compile_options(${target} PRIVATE -UNDEBUG)
        target_link_libraries(${target} PRIVATE
            SystemC::systemc ETISS::etiss
            Boost::log_setup Boost::log Boost::thread Boost::filesystem
        )
        if(core STREQUAL "cv32e40s")
            target_sources(${target} PRIVATE ${PROJECT_SOURCE_DIR}/src/common/util/logging.cpp)
        endif()
        add_test(NAME fivp::common::${target} COMMAND ${target})
        set_tests_properties(fivp::common::${target} PROPERTIES TIMEOUT 15)
    endforeach()

    # Exercise the production direct-RTL lifecycle with a bounded SystemC
    # clock and controlled runtime/injector observations; no RTL model needed.
    add_executable(direct_rtl direct_rtl.cpp)
    target_include_directories(direct_rtl PRIVATE ${PROJECT_SOURCE_DIR}/include/common)
    target_compile_options(direct_rtl PRIVATE -UNDEBUG)
    # ETISS exports the better-enums headers used by util/types.hpp.
    target_link_libraries(direct_rtl PRIVATE SystemC::systemc ETISS::etiss)
    add_test(NAME fivp::common::direct_rtl COMMAND direct_rtl)
    set_tests_properties(fivp::common::direct_rtl PROPERTIES TIMEOUT 15)

    # Exercise the real TLM plugin, proxy fabric and runtime transition code.
    # The test supplies only the abstract CPU hooks and a small state factory.
    add_executable(terminate_ranges
        terminate_ranges.cpp
        ${PROJECT_SOURCE_DIR}/src/common/runtime/runtime.cpp
        ${PROJECT_SOURCE_DIR}/src/common/proxyfabric.cpp
        ${PROJECT_SOURCE_DIR}/src/common/plugin/plugin.cpp
        ${PROJECT_SOURCE_DIR}/src/common/util/config.cpp
        ${PROJECT_SOURCE_DIR}/src/common/util/logging.cpp
    )
    target_include_directories(terminate_ranges PRIVATE
        ${PROJECT_SOURCE_DIR}/include/common
        ${ETISS_INCLUDE_DIRS}
    )
    target_compile_options(terminate_ranges PRIVATE -UNDEBUG -UPERF_MEASUREMENT)
    target_link_libraries(terminate_ranges PRIVATE
        SystemC::systemc ETISS::etiss
        Boost::log_setup Boost::log Boost::thread Boost::filesystem
    )
    foreach(mode write read disabled error)
        add_test(NAME fivp::common::terminate_ranges_${mode}
            COMMAND terminate_ranges ${mode})
        set_tests_properties(fivp::common::terminate_ranges_${mode}
            PROPERTIES TIMEOUT 15)
    endforeach()

    # Use the production state factory, keeping application-specific performance
    # hooks disabled for these standalone runtime regression executables.
    set(runtime_regression_sources
        ${PROJECT_SOURCE_DIR}/src/common/runtime/runtime.cpp
        ${PROJECT_SOURCE_DIR}/src/common/runtime/runtime_states.cpp
        ${PROJECT_SOURCE_DIR}/src/common/proxyfabric.cpp
        ${PROJECT_SOURCE_DIR}/src/common/plugin/plugin.cpp
        ${PROJECT_SOURCE_DIR}/src/common/util/config.cpp
        ${PROJECT_SOURCE_DIR}/src/common/util/logging.cpp
    )
    add_executable(warmup_failure warmup_failure.cpp ${runtime_regression_sources})
    add_executable(memory_hash memory_hash.cpp ${runtime_regression_sources}
        ${PROJECT_SOURCE_DIR}/src/common/util/utility.cpp
        ${PROJECT_SOURCE_DIR}/src/common/util/h5_helper.cpp
    )
    foreach(target warmup_failure memory_hash)
        target_include_directories(${target} PRIVATE
            ${PROJECT_SOURCE_DIR}/include/common
            ${FIVP_ETISS_SC_PATCHED_DIR}/include
            ${ETISS_INCLUDE_DIRS}
        )
        target_compile_options(${target} PRIVATE -UNDEBUG -UPERF_MEASUREMENT)
        target_link_libraries(${target} PRIVATE
            SystemC::systemc ETISS::etiss
            Boost::log_setup Boost::log Boost::thread Boost::filesystem
        )
    endforeach()
    # utility.cpp includes the generated target dictionary. HDF5's imported
    # targets supply the configured library's include paths and dependencies.
    add_dependencies(memory_hash generate_header)
    target_include_directories(memory_hash PRIVATE
        ${PROJECT_BINARY_DIR}/src/common
        ${VERILATOR_INCLUDE_DIRECTORY}
        ${VERILATOR_INCLUDE_DIRECTORY}/vltstd
    )
    target_link_libraries(memory_hash PRIVATE hdf5_cpp-static hdf5-static)
    foreach(mode timeout generic fault)
        add_test(NAME fivp::common::warmup_failure_${mode}
            COMMAND warmup_failure ${mode})
        add_test(NAME fivp::common::warmup_failure_${mode}_position
            COMMAND warmup_failure ${mode} position)
        set_tests_properties(
            fivp::common::warmup_failure_${mode}
            fivp::common::warmup_failure_${mode}_position
            PROPERTIES TIMEOUT 15)
    endforeach()
    add_test(NAME fivp::common::memory_hash
        COMMAND memory_hash ${CMAKE_CURRENT_BINARY_DIR}/memory-hash.h5)
    set_tests_properties(fivp::common::memory_hash PROPERTIES TIMEOUT 15)

    add_executable(h5_mro_io test_h5_mro_io.cpp)
    target_link_libraries(h5_mro_io PRIVATE
        fivp-common
    )
    add_test(NAME fivp::common::h5_mro_io
        COMMAND ${CMAKE_CURRENT_BINARY_DIR}/h5_mro_io ${CMAKE_CURRENT_BINARY_DIR}/mro.h5 1
    )
    set_tests_properties(fivp::common::h5_mro_io
        PROPERTIES DEPENDS h5_mro_io
    )

    add_executable(h5_ds_io test_h5_ds_io.cpp)
    target_link_libraries(h5_ds_io PRIVATE
        fivp-common
    )
    add_test(NAME fivp::common::h5_ds_io
        COMMAND ${CMAKE_CURRENT_BINARY_DIR}/h5_ds_io ${CMAKE_CURRENT_BINARY_DIR}/ds.h5 1
    )
    set_tests_properties(fivp::common::h5_ds_io
        PROPERTIES DEPENDS h5_ds_io
    )

    add_executable(dhash test_dhash.cpp)
    target_link_libraries(dhash PRIVATE
        fivp-common
    )
    add_test(NAME fivp::common::dhash
        COMMAND ${CMAKE_CURRENT_BINARY_DIR}/dhash ${CMAKE_CURRENT_BINARY_DIR}/ds.h5 1
    )
    set_tests_properties(fivp::common::dhash
        PROPERTIES DEPENDS dhash
    )

    add_executable(dhash_asio test_dhash_asio.cpp)
    target_link_libraries(dhash_asio PRIVATE
        fivp-common
        ${Boost_LIBRARIES}
    )

    add_test(NAME fivp::common::dhash_asio
        COMMAND ${CMAKE_CURRENT_BINARY_DIR}/dhash_asio "26262" "/tmp/dhash_asio.h5"
    )
    set_tests_properties(fivp::common::dhash_asio
        PROPERTIES DEPENDS dhash_asio 
    )

    configure_file(test_hash_cost.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/test_hash_cost.cpp @ONLY)
    add_executable(hash_cost 
        ${CMAKE_CURRENT_BINARY_DIR}/test_hash_cost.cpp
    )
    target_compile_definitions(hash_cost PUBLIC
        ${PUBLIC_DEFINITIONS}
    )
    target_include_directories(hash_cost PRIVATE
        #${CMAKE_CURRENT_SOURCE_DIR}/../include/${VP}
        ${PUBLIC_INCLUDES}
        ${PRIVATE_INCLUDES}
    )
    target_link_libraries(hash_cost PRIVATE
        #fivp-common
        #V${TOP_NAME}_vrtlmod
        #${Boost_LIBRARIES}
        ${PRIVATE_LINK_LIBRARIES}
    )
    target_link_libraries(hash_cost PUBLIC
        ${PUBLIC_LINK_LIBRARIES}
    )

    add_test(NAME fivp::common::hash_cost
        COMMAND ${CMAKE_CURRENT_BINARY_DIR}/hash_cost
    )
    set_tests_properties(fivp::common::hash_cost
        PROPERTIES DEPENDS hash_cost 
    )


    add_executable(diff_io test_diff_io.cpp)
    target_compile_definitions(diff_io PUBLIC
        ${PUBLIC_DEFINITIONS}
    )
    target_include_directories(diff_io PRIVATE
        ${PUBLIC_INCLUDES}
        ${PRIVATE_INCLUDES}
    )
    target_link_libraries(diff_io PRIVATE
        ${PRIVATE_LINK_LIBRARIES}
    )
    target_link_libraries(diff_io PUBLIC
        ${PUBLIC_LINK_LIBRARIES}
    )
    add_test(NAME fivp::common::diff_io
        COMMAND ${CMAKE_CURRENT_BINARY_DIR}/diff_io
    )
    set_tests_properties(fivp::common::diff_io
        PROPERTIES DEPENDS diff_io 
    )

    add_executable(memdiff test_memdiff.cpp)
    target_compile_definitions(memdiff PUBLIC
    ${PUBLIC_DEFINITIONS}
    )
    target_include_directories(memdiff PRIVATE
        ${PUBLIC_INCLUDES}
        ${PRIVATE_INCLUDES}
    )
    target_link_libraries(memdiff PRIVATE
        ${PRIVATE_LINK_LIBRARIES}
    )
    target_link_libraries(memdiff PUBLIC
        ${PUBLIC_LINK_LIBRARIES}
    )
    add_test(NAME fivp::common::memdiff
    COMMAND ${CMAKE_CURRENT_BINARY_DIR}/memdiff
    )
    set_tests_properties(fivp::common::memdiff
        PROPERTIES DEPENDS memdiff 
    )
endif()
