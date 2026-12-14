# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Chair of EDA, Technical University of Munich

# The public profiles follow the five configurations evaluated in DATE25.
# Keep resolution independent of dependency discovery so the contract can be
# checked with cmake -P, including reconfiguration and obsolete cache entries.
set(FIVP_SUPPORTED_MODES rtl crb crb_cmsk crb_mls crb_cdif_feec)
set(FIVP_SUPPORTED_VPS cv32e40p cv32e40s cva6 uquintus)

# Storage policy is independent of checkpoint masking and Dhash equivalence.
option(FIVP_STORE_MRO "Persist checkpoint MRO and diff payloads" ON)

function(fivp_resolve_mode mode vp)
    if(NOT mode IN_LIST FIVP_SUPPORTED_MODES)
        message(FATAL_ERROR
            "Unsupported MODE='${mode}'. Choose one of: ${FIVP_SUPPORTED_MODES}. "
            "See docs/build-configurations.md for retired modes and migration.")
    endif()
    if(NOT vp IN_LIST FIVP_SUPPORTED_VPS)
        message(FATAL_ERROR "Unsupported VP='${vp}'. Choose one of: ${FIVP_SUPPORTED_VPS}.")
    endif()
    if(vp STREQUAL "cva6" AND NOT mode STREQUAL "rtl")
        message(FATAL_ERROR "VP=${vp} supports MODE=rtl only; checkpoint and convergence modes are unavailable.")
    endif()
    if(vp STREQUAL "uquintus" AND mode STREQUAL "crb_mls")
        message(FATAL_ERROR "VP=uquintus does not support MODE=crb_mls; ISS migration is unavailable.")
    endif()
    if(vp STREQUAL "cv32e40s" AND NOT mode STREQUAL "rtl" AND NOT mode STREQUAL "crb")
        message(FATAL_ERROR "VP=cv32e40s supports MODE=rtl or crb only; accelerated cooldown is unavailable.")
    endif()

    set(definitions DO_COMPARE_V2 EOS_DIFF)
    if(NOT FIVP_STORE_MRO)
        list(APPEND definitions FIVP_NO_MRO_STORAGE)
    endif()
    set(boot CHECKPOINT)
    set(converge NONE)
    set(expected_FORCE_RTL ON)
    set(expected_SYS_DIFF OFF)
    set(expected_DYNAMIC_SYSHASH_ENABLED OFF)
    set(expected_NOSTORE_DATABASE_OF_DIFFS OFF)
    set(expected_SERIALIZED_DUT_HASH_ENABLED OFF)

    if(mode STREQUAL "rtl" OR mode STREQUAL "crb")
        list(APPEND definitions FORCE_RTL
            DISABLE_DYNAMIC_COOLDOWN_STAGE DISABLE_STATIC_COOLDOWN_STAGE)
        if(mode STREQUAL "rtl")
            set(boot NONE)
        endif()
    elseif(mode STREQUAL "crb_mls")
        set(expected_FORCE_RTL OFF)
        set(converge TEST_SWITCHUP)
        list(APPEND definitions DISABLE_STATIC_COOLDOWN_STAGE DYNAMIC_COOLDOWN_DISABLE_DIFF_CONVERGE)
    else()
        set(expected_SYS_DIFF ON)
        set(converge TEST_MASK)
        list(APPEND definitions FORCE_RTL DISABLE_DYNAMIC_COOLDOWN_STAGE
            STATIC_COOLDOWN_DISABLE_ISS_CONVERGE DHASH_ENABLED SYS_DIFF)
        if(mode STREQUAL "crb_cmsk")
            # Query reference hashes only; never reuse a faulty experiment.
            list(APPEND definitions STATIC_COOLDOWN_DISABLE_DIFF_CONVERGE)
        endif()
    endif()

    # Previously independent flags changed the meaning of MODE. Accept matching
    # old cache entries, but reject conflicts instead of silently changing a run.
    foreach(feature FORCE_RTL SYS_DIFF DYNAMIC_SYSHASH_ENABLED
                    NOSTORE_DATABASE_OF_DIFFS SERIALIZED_DUT_HASH_ENABLED)
        if(DEFINED ${feature})
            if(${feature})
                set(requested ON)
            else()
                set(requested OFF)
            endif()
            if(NOT requested STREQUAL expected_${feature})
                message(FATAL_ERROR
                    "MODE=${mode} fixes ${feature}=${expected_${feature}}, but the cache requests ${requested}. "
                    "Remove the obsolete override with cmake -U${feature}, or use a fresh build directory.")
            endif()
        endif()
    endforeach()

    set(FIVP_MODE_DEFINITIONS "${definitions}" PARENT_SCOPE)
    set(FIVP_DEFAULT_BOOT "${boot}" PARENT_SCOPE)
    set(FIVP_DEFAULT_CONVERGE "${converge}" PARENT_SCOPE)
endfunction()
