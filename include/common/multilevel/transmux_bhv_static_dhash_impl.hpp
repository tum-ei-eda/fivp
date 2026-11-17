// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file transmux_bhv_static_dhash_impl.hpp
/// @date 2024-03-14
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_MULTILEVEL_TRANSMUX_BHV_STATIC_IMPL_HPP__
#define __COMMON_MULTILEVEL_TRANSMUX_BHV_STATIC_IMPL_HPP__

#include "cpu_mux_behavior.hpp"
#include "mask_reference.hpp"

#include "util/logging.hpp"
using namespace fivp::util::logging;

#include "dhash/dhash.hpp"
#include "dhash/shash.hpp"
#include "dhash/dhash_client.hpp"

namespace fivp
{
// #define DEBUG

template <typename vRTLmod_diffAPI_t, typename fault_injector_ptr_t>
MuxEvent_type CpuMultiplexerBehavior::do_static_cooldown(fault_injector_ptr_t fi)
{
    bool eos_encounter = false;
    RuntimeExitManager_type rte = RuntimeExitManager_type::CONTINUE;

    size_t orig_faulty_target_id = fi->get_original_target_id();
    size_t orig_injection_bit = fi->get_original_injection_bit();
    auto orig_injection_cycle = fi->get_original_injection_cycle();
    // first of all remove the previously set RTL finish flag, because we are now entering the second stage of cooldown.
    // fivpcore_.reset_simulation_event_flag(SimulationEventFlags::FINISHED_RTL);
    fivpcore_.set_simulation_event_flag(SimulationEventFlags::ENTERED_SECOND_STAGE_COOLDOWN);

    auto &cro_dir_ids = fivpcore_.get_legal_cro_ids();

    // calculate all deltas of our current simulation time to the future checkpoints
    auto ccc = fivpcore_.get_time<fivp::cc_t>();
    std::list<fivp::cc_t> cro_ids{};
    for (auto const &[id, dir_path] : cro_dir_ids)
    {
        if (id >= ccc)
            cro_ids.emplace_back(id);
    }
#if defined(EOS_DIFF)
    // if we run EOS_DIFF we do not exit this function before FIVP does not indicate so
    cro_ids.emplace_back(static_cast<fivp::cc_t>(-1));
#else
    if (!cro_ids.empty())
#endif
    {
        cro_ids.sort();
        std::map<fivp::cc_t, fivp::cc_t> cc_steps_delta{};
        for (auto const &id : cro_ids)
        {
            auto d = id - ccc;
            cc_steps_delta[id] = d;
            ccc = id;
        }

        // ============================================================================================================
        // Dhash Server Preperation: Launch the TCP Dhash Client and connect to the Dhash server defined by the CLI of
        // this experiment
        std::size_t experiment_number = fivpcore_.frontend().get_experiment_uid();
        std::string const &host_address = fivpcore_.frontend().get_dhash_host_address();
        unsigned long host_port = fivpcore_.frontend().get_dhash_host_port();
        boost::asio::io_context io_context;
        dhash::TCP_Client client(io_context, host_address, std::to_string(host_port));

        client.start();
        LOG_INFO("[CD-2nd] Connection to Dhash Server established.");
        // ============================================================================================================

        // for (const auto &[cro_id, delta_cc] : cc_steps_delta) // bad idea, how would we know enfore that
        // cc_steps_delta is sorted, too?
        fivp::cc_t last_cro_id;
        for (const auto &cro_id : cro_ids)
        {
            LOG_INFO("> entered loop cro_id[", std::to_string(cro_id), "].");
#if defined(EOS_DIFF)
            rte = fivpcore_.check_runtime_exit();
            if (rte != +RuntimeExitManager_type::CONTINUE)
                break;
#endif
#if !defined(SERIALIZED_DUT_HASH_ENABLED)
                // now load the offline core binary into the reference map
#if defined(EOS_DIFF)
            if (cro_id != static_cast<fivp::cc_t>(-1))
            {
                last_cro_id = cro_id;
            }
#endif
            LOG_INFO("> restore REF from cro_id[", std::to_string(last_cro_id), "].");
            if (do_restore_refcore_from_checkpoint(cro_dir_ids.at(last_cro_id)) != 0)
            {
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_CHECKPOINT_RESTORE_UNKNOWN);
                return MuxEvent_type::CONVERGE_ERROR;
            }
#endif
#if defined(DEBUG)
            LOG_INFO("[2nd-CD] Try from ccc[", std::to_string(fivpcore_.get_time<fivp::cc_t>()), "]\t -> chk[",
                     std::to_string(cro_id), "]\t delta[", std::to_string(cc_steps_delta.at(cro_id)), "]");
#endif /*defined(DEBUG)*/

            LOG_INFO("> start sim loop for steps [", std::to_string(cc_steps_delta.at(cro_id)), "].");
            for (fivp::cc_t steps = 0; steps < cc_steps_delta.at(cro_id); ++steps)
            {
                // if(steps%1000==0)
                //     LOG_INFO("> done steps [", std::to_string(steps), "]. len(def_addrs_): [",
                //     std::to_string(def_addrs_.size()),"]");
                advance_simulation();
                // TODO: We need to check each cycle because it seems like it does not recognize exits within the
                // delta_cc blocks
                rte = fivpcore_.check_runtime_exit();
                if (rte != +RuntimeExitManager_type::CONTINUE)
                {
                    break; // some timeout error, we can also stop here.
                }
            }
            eos_encounter = rte == +RuntimeExitManager_type::BREAK_EXIT_CONDITION_MET;
#if !defined(EOS_DIFF)
            if (rte != +RuntimeExitManager_type::CONTINUE)
            {
                break; // some timeout error, we can also stop here.
            }
#endif
#if defined(DEBUG)
            LOG_INFO("[2nd-CD] After progress from ccc[", std::to_string(fivpcore_.get_time<fivp::cc_t>()), "]");
#endif /*defined(DEBUG)*/

            sc_core::wait(SC_ZERO_TIME); // settle for negedge

            // ========================================================================================================
            // FIXME: This one seems to be sketchy. Measurement via FIVPCore::get_time(), i.e., sc_current_time is
            // always one cycle late, although the restore matches...
            ccc = fivpcore_.get_time<fivp::cc_t>();
            // ccc = cro_id;
            LOG_INFO("[MSK]: Check checkpoint at cc[", std::to_string(ccc), "], (",
                     std::to_string(fivpcore_.get_time<double>()), ")");
            // ========================================================================================================
            // Construct the Dhash Request package

#if defined(SYS_DIFF)
            auto sys_diff = generate_system_diff(cro_dir_ids.at(last_cro_id));
            std::size_t sys_hash = fivp::hash_mro(ccc, sys_diff);
#else // defined(SYS_DIFF)
#if defined(DYNAMIC_SYSHASH_ENABLED)
            std::size_t const &sys_hash = dyn_syshash_;
#else
            std::size_t sys_hash = generate_system_hashes()[0].val_;
#endif // defined(DYNAMIC_SYSHASH_ENABLED)
#endif // defined(SYS_DIFF)

            std::size_t vrtl_hash = 0;
#if defined(SERIALIZED_DUT_HASH_ENABLED)
            // why only at checkpoints?
            dhash::HashSerialize dut_serialize;
            dut_serialize << fi->faulty_api_->vrtl_;
            vrtl_hash = dut_serialize.hash();
#else
            // Generate vrtl_hashes
            std::vector<vrtlfi::td::UniqueElementTriplet> const &vrtl_diff =
                generate_runtime_mro<vRTLmod_diffAPI_t, false>(*(fi->diff_api_), ccc);
            vrtl_hash = fivp::hash_mro(ccc, vrtl_diff);
#endif
            LOG_DEBUG("[2nd-CD] Hashes ccc[", std::to_string(fivpcore_.get_time<fivp::cc_t>()), "]\t -> #sys_hash[",
                      std::to_string(sys_hash), "]\t #vrtl_hash[", std::to_string(vrtl_hash), "]");

            dhash::Request req;
#if defined(STATIC_COOLDOWN_DISABLE_DIFF_CONVERGE)
            // if we disable the DIFF converge mode, we switch to read-only Dhash. This mimics only MASKING because the
            // Dhash Server will only contain dhashes from the reference simulation
            req.type_ = dhash::Request::type_t::CHECK_RO;
#else
            req.type_ = dhash::Request::type_t::CHECK_MODIFY_MRO;
#endif
            req.payload_ = {
                .sim_sys_hash_ = sys_hash,        ///< the hashed system state
                .sim_vrtl_hash_ = vrtl_hash,      ///< the hashed vRTL
                .sim_current_cycle_ = ccc,        ///< the current simulation cycle of the client
                .sim_exp_nmb_ = experiment_number ///< the experiment number that sent the request.
            };
            // ========================================================================================================
            // TODO: this will launch a blocking request. We might want to implement a timeout soon, for cases where the
            // Dhash Server crashed or does not respond
            // LOG_DEBUG("[>req]:\n", req._to_string());
            LOG_INFO("[>req]:\n", req._to_string());
            dhash::Response rsp = client.try_mro_blocking(req);
            // LOG_DEBUG("[<rsp]:\n", rsp._to_string());
            LOG_INFO("[<rsp]:\n", rsp._to_string());
            switch (rsp.type_)
            {
            case dhash::Response::type_t::FOUND:
            {
                // LOG_DEBUG("[rsp] found");
                LOG_INFO("[rsp] found");
                // Great, we have found a matching experiment in the DhashCache hosted by the Dhash Server
                // make a last "sanity check" that we are not referencing ourself.
                if (rsp.payload_.match_exp_nmb_ == experiment_number)
                {
                    LOG_WARNING("> self-reference in dhash.");
                    // Self-Reference can happen though since checkpoints can be so close together that the system hash
                    // did not change and the vrtl hash might still be 0 because RTL is masked. In these cases the best
                    // is to keep simulating since self-reference is illegal
                    continue;
                }

                dhash_hit_request_ = req;
                dhash_hit_response_ = rsp;
                return MuxEvent_type::CONVERGE_DHASH_HIT;
            }
            case dhash::Response::type_t::NOT_FOUND:
            {
                LOG_DEBUG("[rsp] not found");
                // merge the DIFF vectors
#if defined(SYS_DIFF) // && !defined(NOSTORE_DATABASE_OF_DIFFS)
                write_diff(ccc, orig_faulty_target_id, orig_injection_bit, orig_injection_cycle, vrtl_hash, sys_hash,
                           vrtl_diff, sys_diff);
#endif
                continue; // try next checkpoint
            }
            case dhash::Response::type_t::MISMATCHING_ID:
            {
                LOG_ERROR("[rsp] mismatch ids");
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_DHASH_RESPONSE_VERIFICATION);
                LOG_ERROR("[Dhash Client] Request/Response pair mismatching IDs:\nreq:\n:", req._to_string(),
                          "\nrsp:\n", rsp._to_string());
                return MuxEvent_type::CONVERGE_ERROR;
            }
            case dhash::Response::type_t::TIMEOUT: // TODO: not implemented yet!
            {
                LOG_ERROR("[rsp] timeout");
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_DHASH_SERVER_TIMEOUT);
                LOG_ERROR("[Dhash Client] Request timeout\nreq:\n:", req._to_string());
                return MuxEvent_type::CONVERGE_ERROR;
            }
            case dhash::Response::type_t::NONE:
                LOG_DEBUG("[rsp] none");
                [[fallthrough]];
            case dhash::Response::type_t::INVALID_REQUEST:
                LOG_DEBUG("[rsp] invalid request");
                [[fallthrough]];
            default:
            {
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_DHASH_REQUEST_INVALID);
                LOG_ERROR("[Dhash Client] Invalid request\nreq:\n:", req._to_string());
                return MuxEvent_type::CONVERGE_ERROR;
            }
            }

#if defined(ENABLE_STATIC_COOLDOWN_ISS_CONVERGE)
            bool micro_arch_equivalent = true; // µicro architecture equivalence flag
            bool MACRO_arch_equivalent = true; // MACRO architecture equivalence flag
            // search for the target ID entries in our list of MACRO targets
            for (const auto &mro_entry : vrtl_diff)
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
                    MACRO_arch_equivalent &=
                        false; // the MRO entry is a MACRO so mark the MACRO state as corrupted (not equivalent)
                }
                else
                {
                    micro_arch_equivalent &= false; // the MRO entry is not a MACRO so must be µicro which makes our
                                                    // set of µicro architecture regsiters corrupt
                }
                if ((micro_arch_equivalent == false)) // && (MACRO_arch_equivalence == false))
                {
                    break; // µicro arch is diff, so no chance to switch up anyway. // both are reset by search algo, so
                           // no need to further search.
                }
            }

            if (micro_arch_equivalent)
            {
                if (!MACRO_arch_equivalent)
                {
                    // we can abstract away
                    return MuxEvent_type::CONVERGE_ISS;
                }
                else
                {
                    // restore the reference simulation syshash
                    std::size_t ref_sys_hash = 0;
                    std::ifstream in_syshash_file;
                    in_syshash_file.open((cro_dir_ids.at(last_cro_id) / "dyn_syshash.bin").string().c_str(),
                                         std::ifstream::binary | std::ifstream::in);
                    if (__LIKELY(in_syshash_file.is_open()))
                    {
                        in_syshash_file.read((char *)&ref_sys_hash, sizeof(ref_sys_hash));
                    }
                    // check whether system is faulty
#if defined(DYNAMIC_SYSHASH_ENABLED)
                    std::size_t const &sys_hash = dyn_syshash_;
#else
#pragma GCC error "serial shash_diff not implemented for static syshashes!"
#endif // defined(DYNAMIC_SYSHASH_ENABLED)
                    bool system_equivalent = ref_sys_hash == sys_hash;
                    if (system_equivalent)
                    {
                        return MuxEvent_type::CONVERGE_REFERENCE;
                    }
                    else
                    {
                        // we can abstract away
                        return MuxEvent_type::CONVERGE_ISS;
                    }
                }
            }
#endif // defined(ENABLE_STATIC_COOLDOWN_ISS_CONVERGE)
        }
    }
    LOG_INFO("> entered exit tail.");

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
// #undef DEBUG
} // namespace fivp

#endif /*__COMMON_MULTILEVEL_TRANSMUX_BHV_STATIC_IMPL_HPP__*/