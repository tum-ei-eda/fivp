// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file transmux_bhv_static_impl.hpp
/// @date 2024-03-14
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_MULTILEVEL_TRANSMUX_BHV_STATIC_IMPL_HPP__
#define __COMMON_MULTILEVEL_TRANSMUX_BHV_STATIC_IMPL_HPP__

#include "cpu_mux_behavior.hpp"
#include "mask_reference.hpp"

#include "util/logging.hpp"
using namespace fivp::util::logging;

namespace fivp
{
// #define DEBUG
// #define FULL_DIFF_INIT
template <typename vRTLmod_diffAPI_t, typename fault_injector_ptr_t>
MuxEvent_type CpuMultiplexerBehavior::do_static_cooldown(fault_injector_ptr_t fi)
{
    // first of all remove the previously set RTL finish flag, because we are now entering the second stage of cooldown.
    // fivpcore_.reset_simulation_event_flag(SimulationEventFlags::FINISHED_RTL);
    fivpcore_.set_simulation_event_flag(SimulationEventFlags::ENTERED_SECOND_STAGE_COOLDOWN);

    // auto interval = fivpcore_.frontend().get_checkpoint_interval();
    // auto fi = std::dynamic_pointer_cast<fivp::FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>>(fault_injector_);
    vrtlfi::td::TDentry const *orig_faulty_target = fi->get_original_target();
    size_t orig_faulty_target_id = fi->get_original_target_id();
    size_t orig_injection_bit = fi->get_original_injection_bit();
    auto orig_injection_cycle = fi->get_original_injection_cycle();
    vrtlfi::td::TDentry const *faulty_target = orig_faulty_target;

#if !defined(STATIC_COOLDOWN_DISABLE_DIFF_CONVERGE)
    auto future_inj_ccs = get_injection_cycles(orig_faulty_target_id, orig_injection_bit);
    // We need to remove this experiment's injection cycle from the list of all injection cycles related targeting this
    // injection bit such that we avoid constructing any MRO for itself or for ones preceeding this experiment injection
    // cycle wise. The Look-up in the MRO Handler should still consider looking up all experiments in the MRO.
    future_inj_ccs.erase(std::remove_if(future_inj_ccs.begin(), future_inj_ccs.end(),
                                        [orig_injection_cycle](auto const &it) { return it <= orig_injection_cycle; }),
                         future_inj_ccs.end());
    bool skip_check_mro = false;
#endif /*!defined(DISABLE_DIFF_CONVERGE)*/

    bool micro_and_MACRO_arch_equivalent = true; // µicro and MACRO architecture equivalence flag
    bool micro_arch_equivalence = true;          // µicro architecture equivalence flag
    bool MACRO_arch_equivalence = true;          // MACRO architecture equivalence flag
    bool system_equivalent = true;               // a static system check whether we are aligned to reference

    auto &cro_dir_ids = fivpcore_.get_legal_cro_ids();

    // calculate all deltas of our current simulation time to the future checkpoints
    auto ccc = fivpcore_.get_time<fivp::cc_t>();
    std::list<fivp::cc_t> cro_ids_sorted{};
    for (auto const &[id, dir_path] : cro_dir_ids)
    {
        if (id >= ccc)
            cro_ids_sorted.emplace_back(id);
    }
    cro_ids_sorted.sort();
    std::map<fivp::cc_t, fivp::cc_t> cc_steps_delta{};
    for (auto const &id : cro_ids_sorted)
    {
        auto d = id - ccc;
        cc_steps_delta[id] = d;
        ccc = id;
    }

    for (const auto &[cro_id, delta_cc] : cc_steps_delta)
    {
        // now load the offline core binary into the reference map
        if (do_restore_refcore_from_checkpoint(cro_dir_ids.at(cro_id)) != 0)
        {
            fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_CHECKPOINT_RESTORE_UNKNOWN);
            return MuxEvent_type::CONVERGE_ERROR;
        }
#if defined(DEBUG)
        LOG_INFO("[2nd-CD] Try from ccc[", std::to_string(fivpcore_.get_time<fivp::cc_t>()), "]\t -> chk[",
                 std::to_string(cro_id), "]\t delta[", std::to_string(delta_cc), "]");
#endif /*defined(DEBUG)*/
        for (fivp::cc_t steps = 1; steps < delta_cc; ++steps)
        {
            advance_simulation();
#if defined(DEBUG)
            sc_core::wait(SC_ZERO_TIME); // settle for negedge
            auto const *runtime_mro =
                &generate_runtime_mro<vRTLmod_diffAPI_t, false>(*(fi->diff_api_), fivpcore_.get_time<fivp::cc_t>());
            LOG_INFO("[2nd-CD] Try from ccc[", std::to_string(fivpcore_.get_time<fivp::cc_t>()), "]\t -> #mro[",
                     std::to_string(runtime_mro->size()), "]\t ->fcmp[",
                     fi->diff_api_->compare_fast(nullptr) == nullptr ? "0]" : "1]");

#endif /*defined(DEBUG)*/
            // advance_simulation_pos_edge();
            // TODO: We need to check each cycle because it seems like it does not recognize exits within the delta_cc
            // blocks
            if (fivpcore_.check_runtime_exit() != +RuntimeExitManager_type::CONTINUE)
            {
                break; // some timeout error, we can also stop here.
            }
        }
        if (fivpcore_.check_runtime_exit() != +RuntimeExitManager_type::CONTINUE)
        {
            break; // some timeout error, we can also stop here.
        }
#if defined(DEBUG)
        LOG_INFO("[2nd-CD] After progress from ccc[", std::to_string(fivpcore_.get_time<fivp::cc_t>()), "]");
#endif /*defined(DEBUG)*/

        sc_core::wait(SC_ZERO_TIME); // settle for negedge
#if !defined(FULL_DIFF_INIT)
        faulty_target = fi->diff_api_->compare_fast(
            faulty_target); // Assuming the full DIFF-API includes µicro and MACRO architectural registers, any target
                            // returned other than none (=nullptr) would mean a deviation from the reference. We always
                            // start the comparison with the previously first found differing one for minimum overhead.
        micro_and_MACRO_arch_equivalent = faulty_target == nullptr; // µicro and MACRO architecture equivalence flag
        system_equivalent = false;
#else
        auto ccc = fivpcore_.get_time<fivp::cc_t>();
        // force_delta_cycle_settle == false, should keep input ports like clock as was during posedge eval. We need
        // this because the checkpoints are recorded at posedge event.
        auto const *runtime_mro = &generate_runtime_mro<vRTLmod_diffAPI_t, false>(*(fi->diff_api_), ccc);
        micro_and_MACRO_arch_equivalent = (runtime_mro->size() == 0); // SYS hash DIFF not always included
        system_equivalent = false;
#if defined(DEBUG)
        for (auto const &mro_entry : *runtime_mro)
        {
            LOG_OBLIGAT("\t\ttid[", std::to_string(mro_entry.target_id_), "]");
        }
#endif /*defined(DEBUG)*/
#endif

        if (micro_and_MACRO_arch_equivalent == true)
        {
            LOG_DEBUG("[2nd-CD] micro_and_MACRO_arch_equivalent == true");

            // the µicro and MACRO architecture are equal.
            // system_equivalent = memcmp_sim_vs_checkpoint(cro_dir_ids.at(cro_id)) == 0;
            // we can also generate the system hash diffs here and check for emptyness (no diff in system vs. checkpoint
            // at `ccc`)
            system_equivalent = generate_system_hash_diff_mro(cro_dir_ids.at(cro_id), ccc).empty();
            // auto runtime_mro = generate_runtime_mro_with_system_hash_diff<vRTLmod_diffAPI_t, false>(*(fi->diff_api_),
            // ccc, cro_dir_ids.at(cro_id));
            if //(runtime_mro.empty())
                (system_equivalent == true)
            {
                LOG_DEBUG("[2nd-CD] system_equivalent = = true");
                // the system is ok, we can therefore assume this experiment to be equal to the reference run
                // CASE REFERENCE: Everything is aligned so we can stop simulation here and assume GOLDEN REFERENCE
                // LOG_OBLIGAT("Succesfully the fault went away. Use reference!");
                // fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_MASKED);
                return MuxEvent_type::CONVERGE_REFERENCE;
            }
            else
            {
                LOG_DEBUG("[2nd-CD] system_equivalent == false");
#if !defined(STATIC_COOLDOWN_DISABLE_ISS_CONVERGE)
                // CASE ABSTRACTABLE: µicro+MACRO state seems clean, but the fault propagated out of core
                // LOG_OBLIGAT("Finishing at ISS level!");
                // fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_ISS);
                return MuxEvent_type::CONVERGE_ISS;
#else
                // continue; // no ISS enabled, so let's try with the next checkpoint (alternatively just finish on RTL
                // this time for real)
                // return MuxEvent_type::CONVERGE_RTL;
#endif
            }
        }
        // -> pseudo-else if we are here, we might as well try to DIFF or ISS (if enabled)
        {
            LOG_DEBUG("[2nd-CD] micro_and_MACRO_arch_equivalent == false");
            // the µicro and MACRO architecture are not equal, so let's find out which one or maybe if both of them are
            // corrupted.
            auto ccc = fivpcore_.get_time<fivp::cc_t>();
#if !defined(STATIC_COOLDOWN_DISABLE_DIFF_CONVERGE)
#if !defined(FULL_DIFF_INIT)
            auto const * /*was not declared yet*/
#endif
                runtime_mro = &generate_runtime_mro_with_system_hash_diff<vRTLmod_diffAPI_t, false>(
                    *(fi->diff_api_), ccc, cro_dir_ids.at(cro_id));
            //    generate_runtime_mro<vRTLmod_diffAPI_t, false, /* WITH_SYSTEM_HASH */ true>(*(fi->diff_api_), ccc);
            if (skip_check_mro == false)
            {
                auto ret_check = check_mro(ccc, orig_faulty_target_id, orig_injection_bit, orig_injection_cycle);

                // auto ret = CpuMultiplexerBehavior::try_diff_mask<VRTLMODAPI_DIFF>(
                //     *(fi->diff_api_), ccc, orig_faulty_target_id, orig_injection_bit, orig_injection_cycle,
                //     /* write_this_mro */ true);

                switch (ret_check)
                {
                case MRO_Check_result::MRO_CHECK_LOOKUP_MASK: // nice. We found a matching mask in the lookup. Which
                                                              // lookup caused this will be handled in the
                                                              // prepare_finish_mask_ref()
                    // fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_DIFF_MASKED);
                    return MuxEvent_type::CONVERGE_MASK_REFERENCE;
                case MRO_Check_result::MRO_CHECK_MISMATCH:
                    // continue checking and constructing new MROs until we misalign at system level
                    break;
                case MRO_Check_result::MRO_CHECK_SELF_MASK:
                    // fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_MASKED);
                    return MuxEvent_type::CONVERGE_REFERENCE; // this should have been caught in the fast compare
                                                              // already. Something is clearly wrong here!
                case MRO_Check_result::MRO_CHECK_NO_LOOKUP_POSSIBLE:
                    skip_check_mro = true;
                    break;
                default: // aka ERRORs, UNDEFs, etc.
                    LOG_ERROR("Diff Mask Lookup Error!");
                    fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_DIFF_MASK_CHECK);
                    return MuxEvent_type::CONVERGE_ERROR; // TODO: sure about this here? Kinda correct since we do
                                                          // not want any potential simulation artifacts
                }
            }
            bool futures_found = std::find_if(future_inj_ccs.begin(), future_inj_ccs.end(), [ccc](uint64_t inj_cycle)
                                              { return ccc >= inj_cycle; }) != future_inj_ccs.end();
            // TODO: A lightweight lookahead into the cached MRO lookup would be good to determine if a generation
            // of a runtime MRO is even necessary. Another option would be to let the check_mro function that does
            // the cached lookup  generate the runtime mro on demand. If it does not generate a runtime mro we can
            // decide to do it for futures anyway. Additionally, we should use the check_mro
            // MRO_CHECK_NO_LOOKUP_POSSIBLE to leave this MRO based state for future cycles in case we also do not
            // need to create futures, i.e., force an RTL_CONVERGE. Caution! This might alter performance statistics
            // because we are shortcutting for low density campaigns (which would be the correct way to go anyway).
#if !defined(DEF_ALWAYS_WRITE_MRO)
            // Check whether we really want to keep write this MRO. We keep if the current simulation cycle is
            // within the range of another experiments injection cycle, which we derive from the groups of
            // MROs in the MRO database
            bool do_write_mro = futures_found;
            // TODO: but we should make a check here whether there are any future experiment that could profit
            // from this experiment. I.e., why keep diff checking when we do not have anything to use it for in
            // the future In fact, we should do the reverse before even constructing an MRO, i.e., are there any
            // existing MROs from past experiments.
            if (do_write_mro)
#endif
            {
                if (auto ret_write = write_mro(ccc, orig_faulty_target_id, orig_injection_bit, orig_injection_cycle))
                {
                    LOG_ERROR("Diff Mask Write Error!");
                    fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_SIMULATION_DATA_CORRUPTED);
                    return MuxEvent_type::CONVERGE_ERROR; // TODO: sure about this here? Kinda correct since we do
                                                          // not want any potential simulation artifacts
                }
            }

#else /*defined(STATIC_COOLDOWN_DISABLE_DIFF_CONVERGE) -> NO DIFF checking */
#if !defined(FULL_DIFF_INIT)
            auto const *runtime_mro = &generate_runtime_mro<vRTLmod_diffAPI_t, false>(*(fi->diff_api_), ccc);
#endif
#endif /*defined(STATIC_COOLDOWN_DISABLE_DIFF_CONVERGE) -> NO DIFF checking */
#if !defined(STATIC_COOLDOWN_DISABLE_ISS_CONVERGE)
            micro_arch_equivalence = true; // µicro architecture equivalence flag
            MACRO_arch_equivalence = true; // MACRO architecture equivalence flag
            // search for the target ID entries in our list of MACRO targets
            for (const auto &mro_entry : *runtime_mro)
            {
                if (((int16_t)mro_entry.target_id_) < 0)
                {
                    continue; // is a SYSTEM_HASH_DIFF entry
                }
                // we go through all MRO entries since we want to determine the type of corruption we are facing
                // (µicro&MACRO, only MACRO, only µicro)
                auto MACRO_reg_found = MACRO_regs_map_.find(mro_entry.target_id_);
                if (MACRO_reg_found != MACRO_regs_map_.end())
                {
                    MACRO_arch_equivalence &=
                        false; // the MRO entry is a MACRO so mark the MACRO state as corrupted (not equivalent)
                }
                else
                {
                    micro_arch_equivalence &= false; // the MRO entry is not a MACRO so must be µicro which makes our
                                                     // set of µicro architecture regsiters corrupt
                }
                if ((micro_arch_equivalence == false)) // && (MACRO_arch_equivalence == false))
                {
                    break; // µicro arch is diff, so no chance to switch up anyway. // both are reset by search algo, so
                           // no need to further search.
                }
            }
            if (micro_arch_equivalence == true && MACRO_arch_equivalence == false)
            {
                // only abstractable (MACROs) are corrupted. NO matter what the system looks like we can just switch up
                // to ISS here!
                // fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_ISS);
                return MuxEvent_type::CONVERGE_ISS;
                // NOTE: we do not check the system state here. This is because it does not matter. We assume a switch
                // up is always more beneficial than hoping for a full mask in the foreseeable future. Since the ISS
                // simulation will work with any corrupted system state, we also do not need to check here. The system
                // check is only needed to look for full mask, i.e., assume reference simulation.
            }
#endif /*!defined(STATIC_COOLDOWN_DISABLE_ISS_CONVERGE)*/
        }
    }

    // check once more since we could have left by running out of checkpoint reference objects.
    fivpcore_.check_runtime_exit();

    auto f = fivpcore_.get_simulation_event_flags();
    if (f & (+SimulationEventFlags::RUNTIME_EXIT_MANAGER_PROGRAM_COUNTER_DECODE |
             +SimulationEventFlags::RUNTIME_EXIT_MANAGER_INSTRUCTION_DATA_DECODE |
             +SimulationEventFlags::RUNTIME_EXIT_DETECTABLE_UNRECOVERABLE_ERROR))
    {
        // fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_RTL);
        return MuxEvent_type::CONVERGE_TERMINATE_EXIT;
    }
    else if (f & +SimulationEventFlags::RUNTIME_EXIT_MANAGER_MAX_CYCLE_COUNT)
    {
        // fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_RTL);
        return MuxEvent_type::CONVERGE_TERMINATE_TIMEOUT;
    }

    // if we have not finished in any other way (CRO matches or DUEs) we have run out of checkpoints, thus let the pure
    // RTL sim finish the job
    // fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_RTL);
    return MuxEvent_type::CONVERGE_RTL;
}
// #undef FULL_DIFF_INIT
// #undef DEBUG
} // namespace fivp

#endif /*__COMMON_MULTILEVEL_TRANSMUX_BHV_STATIC_IMPL_HPP__*/