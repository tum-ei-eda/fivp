# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Chair of EDA, Technical University of Munich

# Run directly with: cmake -P tests/test_build_modes.cmake
# Child processes contain expected fatal errors; no project or dependencies are
# configured. Keep expectations here independent of the resolver's branches.
cmake_minimum_required(VERSION 3.19)
include("${CMAKE_CURRENT_LIST_DIR}/../cmake/FivpModes.cmake")

function(expect_equal actual expected context)
    if(NOT "${actual}" STREQUAL "${expected}")
        message(FATAL_ERROR "${context}: expected '${expected}', got '${actual}'")
    endif()
endfunction()

function(expect_definitions)
    foreach(definition IN LISTS ARGN)
        if(NOT definition IN_LIST FIVP_MODE_DEFINITIONS)
            message(FATAL_ERROR "Missing ${definition}: ${FIVP_MODE_DEFINITIONS}")
        endif()
    endforeach()
endfunction()

function(reject_definitions)
    foreach(definition IN LISTS ARGN)
        if(definition IN_LIST FIVP_MODE_DEFINITIONS)
            message(FATAL_ERROR "Unexpected ${definition}: ${FIVP_MODE_DEFINITIONS}")
        endif()
    endforeach()
endfunction()

function(expect_result definitions boot converge context)
    # Definition ordering is not part of the public contract.
    list(SORT definitions)
    set(actual "${FIVP_MODE_DEFINITIONS}")
    list(SORT actual)
    expect_equal("${actual}" "${definitions}" "${context} definitions")
    expect_equal("${FIVP_DEFAULT_BOOT}" "${boot}" "${context} boot")
    expect_equal("${FIVP_DEFAULT_CONVERGE}" "${converge}" "${context} convergence")
endfunction()

if(FIVP_TEST_CHILD)
    fivp_resolve_mode("${FIVP_TEST_MODE}" "${FIVP_TEST_VP}")
    if(FIVP_TEST_COMPARE)
        expect_result("${FIVP_TEST_DEFINITIONS}" "${FIVP_TEST_BOOT}"
            "${FIVP_TEST_CONVERGE}" "${FIVP_TEST_MODE}/${FIVP_TEST_VP}")
    endif()
    return()
endif()

set(advertised_modes "${FIVP_SUPPORTED_MODES}")
set(advertised_vps "${FIVP_SUPPORTED_VPS}")
list(SORT advertised_modes)
list(SORT advertised_vps)
expect_equal("${advertised_modes}" "crb;crb_cdif_feec;crb_cmsk;crb_mls;rtl" "public profiles")
expect_equal("${advertised_vps}" "cv32e40p;cv32e40s;cva6;uquintus" "public cores")

# Save an independently checked result for later core, cache and reentry tests.
macro(save_contract mode boot converge)
    expect_equal("${FIVP_DEFAULT_BOOT}" "${boot}" "${mode} boot")
    expect_equal("${FIVP_DEFAULT_CONVERGE}" "${converge}" "${mode} convergence")
    expect_definitions(DO_COMPARE_V2 EOS_DIFF)
    reject_definitions(DYNAMIC_SYSHASH_ENABLED NOSTORE_DATABASE_OF_DIFFS
        SERIALIZED_DUT_HASH_ENABLED STALE_DEFINITION)
    set(unique_definitions "${FIVP_MODE_DEFINITIONS}")
    list(REMOVE_DUPLICATES unique_definitions)
    expect_equal("${FIVP_MODE_DEFINITIONS}" "${unique_definitions}" "${mode} duplicate definitions")
    set(contract_${mode}_definitions "${FIVP_MODE_DEFINITIONS}")
    set(contract_${mode}_boot "${boot}")
    set(contract_${mode}_converge "${converge}")
endmacro()

# RTL has no checkpoint boot or accelerated cooldown.
set(FIVP_MODE_DEFINITIONS STALE_DEFINITION)
set(FIVP_DEFAULT_BOOT STALE_BOOT)
set(FIVP_DEFAULT_CONVERGE STALE_CONVERGE)
fivp_resolve_mode(rtl cv32e40p)
expect_definitions(FORCE_RTL DISABLE_DYNAMIC_COOLDOWN_STAGE DISABLE_STATIC_COOLDOWN_STAGE)
reject_definitions(SYS_DIFF DHASH_ENABLED)
save_contract(rtl NONE NONE)

# CRB changes startup to checkpoint restore and still executes the tail at RTL.
fivp_resolve_mode(crb cv32e40p)
expect_definitions(FORCE_RTL DISABLE_DYNAMIC_COOLDOWN_STAGE DISABLE_STATIC_COOLDOWN_STAGE)
reject_definitions(SYS_DIFF DHASH_ENABLED)
save_contract(crb CHECKPOINT NONE)

# CMSK queries the static reference checkpoints, without prior-fault reuse or ISS.
fivp_resolve_mode(crb_cmsk cv32e40p)
expect_definitions(FORCE_RTL DISABLE_DYNAMIC_COOLDOWN_STAGE
    STATIC_COOLDOWN_DISABLE_ISS_CONVERGE STATIC_COOLDOWN_DISABLE_DIFF_CONVERGE
    SYS_DIFF DHASH_ENABLED)
reject_definitions(DISABLE_STATIC_COOLDOWN_STAGE)
save_contract(crb_cmsk CHECKPOINT TEST_MASK)

# MLS tracks live state and permits switch-up, with no static checkpoint queries.
fivp_resolve_mode(crb_mls cv32e40p)
expect_definitions(DISABLE_STATIC_COOLDOWN_STAGE DYNAMIC_COOLDOWN_DISABLE_DIFF_CONVERGE)
reject_definitions(FORCE_RTL DISABLE_DYNAMIC_COOLDOWN_STAGE SYS_DIFF DHASH_ENABLED)
save_contract(crb_mls CHECKPOINT TEST_SWITCHUP)

# CDIF+FEEC enables static differential convergence and retained diff history.
fivp_resolve_mode(crb_cdif_feec cv32e40p)
expect_definitions(FORCE_RTL DISABLE_DYNAMIC_COOLDOWN_STAGE
    STATIC_COOLDOWN_DISABLE_ISS_CONVERGE SYS_DIFF DHASH_ENABLED)
reject_definitions(DISABLE_STATIC_COOLDOWN_STAGE STATIC_COOLDOWN_DISABLE_DIFF_CONVERGE)
save_contract(crb_cdif_feec CHECKPOINT TEST_MASK)

# Repeated resolution in one scope must replace all earlier results.
foreach(mode IN ITEMS rtl crb_cmsk crb_mls crb_cdif_feec crb rtl)
    fivp_resolve_mode("${mode}" cv32e40p)
    expect_result("${contract_${mode}_definitions}" "${contract_${mode}_boot}"
        "${contract_${mode}_converge}" "reentry ${mode}")
endforeach()

function(expect_success mode vp)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -DFIVP_TEST_CHILD=ON -DFIVP_TEST_COMPARE=ON
            "-DFIVP_TEST_MODE=${mode}" "-DFIVP_TEST_VP=${vp}"
            "-DFIVP_TEST_DEFINITIONS=${contract_${mode}_definitions}"
            "-DFIVP_TEST_BOOT=${contract_${mode}_boot}"
            "-DFIVP_TEST_CONVERGE=${contract_${mode}_converge}"
            ${ARGN} -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Expected ${mode}/${vp} ${ARGN} to succeed:\n${output}${error}")
    endif()
endfunction()

function(expect_failure mode vp diagnostic)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -DFIVP_TEST_CHILD=ON
            "-DFIVP_TEST_MODE=${mode}" "-DFIVP_TEST_VP=${vp}"
            ${ARGN} -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(result EQUAL 0)
        message(FATAL_ERROR "Expected ${mode}/${vp} ${ARGN} to fail")
    endif()
    if(NOT "${output}${error}" MATCHES "${diagnostic}")
        message(FATAL_ERROR "Expected diagnostic '${diagnostic}':\n${output}${error}")
    endif()
endfunction()

# Exercise supported pairs independently of the module's advertised lists.
foreach(mode IN ITEMS rtl crb crb_cmsk crb_mls crb_cdif_feec)
    expect_success("${mode}" cv32e40p)
endforeach()
expect_success(rtl cv32e40s)
expect_success(crb cv32e40s)
expect_success(rtl cva6)
expect_success(rtl uquintus)
foreach(mode IN ITEMS crb crb_cmsk crb_cdif_feec)
    expect_success("${mode}" uquintus)
endforeach()

# Retention is independent of every supported core/profile contract. It only
# adds the writer gate; hash, checkpoint, EOS and convergence settings stay put.
expect_equal("${FIVP_STORE_MRO}" "ON" "MRO storage default")
foreach(pair IN ITEMS
        "cv32e40p/rtl" "cv32e40p/crb" "cv32e40p/crb_cmsk"
        "cv32e40p/crb_mls" "cv32e40p/crb_cdif_feec"
        "cv32e40s/rtl" "cv32e40s/crb" "cva6/rtl"
        "uquintus/rtl" "uquintus/crb" "uquintus/crb_cmsk" "uquintus/crb_cdif_feec")
    string(REPLACE "/" ";" parts "${pair}")
    list(GET parts 0 vp)
    list(GET parts 1 mode)
    set(expected_with_storage "${contract_${mode}_definitions}")
    set(FIVP_STORE_MRO OFF)
    fivp_resolve_mode("${mode}" "${vp}")
    expect_result("${expected_with_storage};FIVP_NO_MRO_STORAGE"
        "${contract_${mode}_boot}" "${contract_${mode}_converge}" "${pair} storage off")
    set(FIVP_STORE_MRO ON)
    fivp_resolve_mode("${mode}" "${vp}")
    expect_result("${expected_with_storage}" "${contract_${mode}_boot}"
        "${contract_${mode}_converge}" "${pair} storage on again")
endforeach()

# Matching legacy cache entries are harmless, including CMake's boolean spellings.
expect_success(rtl cv32e40p -DFORCE_RTL:BOOL=TRUE -DSYS_DIFF:BOOL=FALSE
    -DDYNAMIC_SYSHASH_ENABLED:BOOL=NO -DNOSTORE_DATABASE_OF_DIFFS:BOOL=0
    -DSERIALIZED_DUT_HASH_ENABLED:BOOL=OFF)
expect_success(crb cv32e40s -DFORCE_RTL:BOOL=1 -DSYS_DIFF:BOOL=OFF)
expect_success(crb_cmsk cv32e40p -DFORCE_RTL:BOOL=YES -DSYS_DIFF:BOOL=TRUE)
expect_success(crb_mls cv32e40p -DFORCE_RTL:BOOL=OFF -DSYS_DIFF:BOOL=NO)
expect_success(crb_cdif_feec cv32e40p -DFORCE_RTL:BOOL=ON -DSYS_DIFF:BOOL=1
    -DNOSTORE_DATABASE_OF_DIFFS:BOOL=OFF)

foreach(mode IN ITEMS rtl crb crb_cmsk crb_mls crb_cdif_feec)
    foreach(feature IN ITEMS DYNAMIC_SYSHASH_ENABLED NOSTORE_DATABASE_OF_DIFFS SERIALIZED_DUT_HASH_ENABLED)
        expect_failure("${mode}" cv32e40p "fixes ${feature}=OFF" "-D${feature}:BOOL=ON")
    endforeach()
endforeach()
foreach(mode IN ITEMS rtl crb crb_mls)
    expect_failure("${mode}" cv32e40p "fixes SYS_DIFF=OFF" -DSYS_DIFF:BOOL=ON)
endforeach()
foreach(mode IN ITEMS crb_cmsk crb_cdif_feec)
    expect_failure("${mode}" cv32e40p "fixes SYS_DIFF=ON" -DSYS_DIFF:BOOL=OFF)
endforeach()
foreach(mode IN ITEMS rtl crb crb_cmsk crb_cdif_feec)
    expect_failure("${mode}" cv32e40p "fixes FORCE_RTL=ON" -DFORCE_RTL:BOOL=OFF)
endforeach()
expect_failure(crb_mls cv32e40p "fixes FORCE_RTL=OFF" -DFORCE_RTL:BOOL=ON)

foreach(mode IN ITEMS crb crb_cmsk crb_mls crb_cdif_feec)
    expect_failure("${mode}" cva6 "VP=cva6 supports MODE=rtl only")
endforeach()
expect_failure(crb_mls uquintus "VP=uquintus does not support MODE=crb_mls")
foreach(mode IN ITEMS crb_cmsk crb_mls crb_cdif_feec)
    expect_failure("${mode}" cv32e40s "VP=cv32e40s supports MODE=rtl or crb only")
endforeach()
foreach(mode IN ITEMS iss smsk tmsk tmsk_tiss smsk_sdif tmsk_smsk
        tmsk_tiss_smsk_sdif smsk_siss tmsk_tiss_tdif tmsk_tiss_tdif_smsk_siss_sdif
        shash_cmsk_ciss hash_cmsk_cdif_ciss serial_smsk_sdif crb_dif_dod_doh unknown RTL "")
    expect_failure("${mode}" cv32e40p "Unsupported MODE=")
endforeach()
expect_failure(rtl unknown "Unsupported VP=")
expect_failure(rtl "" "Unsupported VP=")

message(STATUS "Build profile contracts, core support, cache conflicts and reentry passed")
