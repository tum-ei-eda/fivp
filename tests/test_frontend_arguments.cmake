# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Chair of EDA, Technical University of Munich

# Exercise the real option schema and startup boundary without a simulator fixture.
# Run with -DFIVP_EXE=/path/to/fivp-core -DTEST_ROOT=/path/to/test-output -P this-file.
cmake_minimum_required(VERSION 3.19)

if(NOT DEFINED FIVP_EXE OR NOT EXISTS "${FIVP_EXE}" OR IS_DIRECTORY "${FIVP_EXE}")
    message(FATAL_ERROR "FIVP_EXE must name a built FIVP executable")
endif()
if(NOT DEFINED TEST_ROOT OR "${TEST_ROOT}" STREQUAL "")
    message(FATAL_ERROR "TEST_ROOT must name a dedicated test directory")
endif()
get_filename_component(FIVP_EXE "${FIVP_EXE}" ABSOLUTE)
get_filename_component(TEST_ROOT "${TEST_ROOT}" ABSOLUTE)
set(input_dir "${TEST_ROOT}/inputs")
file(MAKE_DIRECTORY "${input_dir}")

function(expect_frontend name outcome diagnostics)
    set(case_dir "${TEST_ROOT}/cases/${name}")
    file(REMOVE_RECURSE "${case_dir}")
    file(MAKE_DIRECTORY "${case_dir}")
    execute_process(
        COMMAND "${FIVP_EXE}" --out "${case_dir}/output" ${ARGN}
        WORKING_DIRECTORY "${case_dir}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error
        TIMEOUT 5
    )
    set(transcript "${output}${error}")
    # sc_main currently returns 1 for both help and a rejected frontend. A signal,
    # timeout, successful simulation, or another exit code must fail this test.
    if(NOT "${status}" STREQUAL "1")
        message(FATAL_ERROR "${name}: expected normal exit 1, got '${status}'\n${transcript}")
    endif()
    if(outcome STREQUAL "help")
        if(NOT transcript MATCHES "Allowed options" OR transcript MATCHES "Error:")
            message(FATAL_ERROR "${name}: expected frontend help\n${transcript}")
        endif()
    elseif(outcome STREQUAL "error")
        if(NOT transcript MATCHES "Error:" OR transcript MATCHES "Allowed options")
            message(FATAL_ERROR "${name}: expected a frontend error before help/startup\n${transcript}")
        endif()
    elseif(outcome STREQUAL "startup_error")
        if(transcript MATCHES "Allowed options")
            message(FATAL_ERROR "${name}: expected a configuration error, got help\n${transcript}")
        endif()
    else()
        message(FATAL_ERROR "Invalid test outcome '${outcome}'")
    endif()
    foreach(expected IN LISTS diagnostics)
        string(FIND "${transcript}" "${expected}" found)
        if(found EQUAL -1)
            message(FATAL_ERROR "${name}: missing diagnostic '${expected}'\n${transcript}")
        endif()
    endforeach()
    # The working directory starts empty. This checks etiss.ini, the requested
    # output directory, and any other backend-created files or directories.
    file(GLOB_RECURSE created LIST_DIRECTORIES TRUE RELATIVE "${case_dir}" "${case_dir}/*")
    if(created)
        message(FATAL_ERROR "${name}: frontend-only invocation created output: ${created}")
    endif()
    if(NOT outcome STREQUAL "startup_error" AND
       (transcript MATCHES "Output directory:" OR transcript MATCHES "Build profile:"))
        message(FATAL_ERROR "${name}: frontend-only invocation reached runtime setup\n${transcript}")
    endif()
endfunction()

file(WRITE "${input_dir}/help with spaces.args" [=[
# Exercise actual FIVP types, booleans, quoting, and required options from a file.
--help
--checkpoint_interval 17
--start_checkpoint 1
--end_checkpoint 33
--reference=false
--force_rtl
--dump_macro_arch=false
--experiment_uid 9
--mode RTL
--boot NONE
--converge NONE
-o "output with spaces"
--elfs "program with spaces.elf"
--pf "plugins with spaces.ini"
--etiss "unused etiss.ini"
--vp "unused vp.ini"
]=])
expect_frontend(cli_help help "--args-file" --help)
expect_frontend(short_help help "--checkpoint_interval" -h)
expect_frontend(file_help help "--force_rtl" --args-file "${input_dir}/help with spaces.args")

# Unknown options, backend arguments and positional values must all stop before
# notify()/ETISS setup, including when --help was also supplied.
expect_frontend(unknown_long error "--unknown" --unknown)
expect_frontend(unknown_short error "-z" -z)
expect_frontend(raw_etiss_option error "-i" -iother-etiss.ini)
expect_frontend(raw_verilator_option error "unexpected positional argument: +verilator+seed+1" +verilator+seed+1)
expect_frontend(bare_argument error "unexpected positional argument: bare" bare)
expect_frontend(after_delimiter error "unexpected positional argument: --unknown" -- --unknown)
expect_frontend(abbreviated_option error "--bo" --bo NONE)
expect_frontend(abbreviated_file_selector error "--args-fil" --args-fil "${input_dir}/help with spaces.args")
expect_frontend(unknown_with_help error "--unknown" --help --unknown)
expect_frontend(missing_file_path error "--args-file" --args-file)
expect_frontend(empty_file_path error "--args-file" --args-file=)
expect_frontend(missing_file error "cannot open argument file;missing.args" --args-file "${input_dir}/missing.args")

file(WRITE "${input_dir}/typo.args" "--help\n--checkpoint_interva 17\n")
expect_frontend(file_typo error "argument file ';--checkpoint_interva" --args-file "${input_dir}/typo.args")
file(WRITE "${input_dir}/backend.args" "+verilator+seed+1\n")
expect_frontend(file_backend_option error "argument file ';unexpected positional argument: +verilator+seed+1"
    --args-file "${input_dir}/backend.args")
file(WRITE "${input_dir}/nested.args" "--args-file 'help with spaces.args'\n")
expect_frontend(nested_file error "argument file ';nested --args-file is not supported"
    --args-file "${input_dir}/nested.args")

# Per-source type validation must reject invalid values even when an explicit
# CLI value would otherwise override them; help must not hide that error.
file(WRITE "${input_dir}/bad-number.args" "--checkpoint_interval nope\n")
expect_frontend(overridden_bad_number error "argument file ';checkpoint_interval;nope"
    --args-file "${input_dir}/bad-number.args" --checkpoint_interval 4 --help)
file(WRITE "${input_dir}/bad-bool.args" "--force_rtl=perhaps\n")
expect_frontend(overridden_bad_bool error "argument file ';force_rtl;perhaps"
    --args-file "${input_dir}/bad-bool.args" --force_rtl=false --help)
file(WRITE "${input_dir}/duplicate.args" "--checkpoint_interval 1 --checkpoint_interval 2\n")
expect_frontend(overridden_duplicate error "argument file ';checkpoint_interval;cannot be specified more than once"
    --args-file "${input_dir}/duplicate.args" --checkpoint_interval 4 --help)

# Valid argument syntax must also fail cleanly if the selected ETISS input is
# missing or its generated output cannot be opened. Neither reaches ETISS init.
expect_frontend(missing_etiss_input startup_error "Could not open ETISS base config at"
    --elfs unused.elf --pf unused.ini --boot NONE --converge NONE
    --etiss "${input_dir}/missing-etiss.ini")
set(etiss_input "[StringConfigurations]\n# Preserve this input on output failure.\n")
file(WRITE "${input_dir}/etiss.ini" "${etiss_input}")
expect_frontend(missing_output_parent startup_error "Could not open ETISS out config at"
    --elfs unused.elf --pf unused.ini --boot NONE --converge NONE
    --etiss "${input_dir}/etiss.ini")
file(READ "${input_dir}/etiss.ini" remaining_etiss_input)
if(NOT remaining_etiss_input STREQUAL etiss_input)
    message(FATAL_ERROR "Output failure modified the ETISS input configuration")
endif()

message(STATUS "Native frontend argument checks passed")
