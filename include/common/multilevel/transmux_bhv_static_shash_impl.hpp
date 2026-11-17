// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file transmux_bhv_static_shash_impl.hpp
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
    if (!cro_ids.empty())
    {
        auto start_cc = ccc;
        cro_ids.sort();
        std::map<fivp::cc_t, fivp::cc_t> cc_steps_delta{};
        for (auto const &id : cro_ids)
        {
            auto d = id - start_cc;
            cc_steps_delta[id] = d;
            start_cc = id;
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

        for (const auto &[cro_id, delta_cc] : cc_steps_delta)
        {
            bool runtime_except = false;
#if defined(DEBUG)
            LOG_INFO("[2nd-CD] Try from ccc[", std::to_string(fivpcore_.get_time<fivp::cc_t>()), "]\t -> chk[",
                     std::to_string(cro_id), "]\t delta[", std::to_string(delta_cc), "]");
#endif /*defined(DEBUG)*/
            for (fivp::cc_t steps = 0; steps < delta_cc; ++steps)
            {
                advance_simulation();
                // TODO: We need to check each cycle because it seems like it does not recognize exits within the
                // delta_cc blocks
                ++ccc;
                if (fivpcore_.check_runtime_exit() != +RuntimeExitManager_type::CONTINUE)
                {
                    runtime_except = true;
                    break; // some timeout error, we can also stop here.
                }

                if ((ccc % 100) == 0)
                {
                    // do SHASH equivalence check
                    sc_core::wait(SC_ZERO_TIME); // settle for negedge

                    dhash::HashSerialize dut_serialize;
                    dut_serialize << fi->faulty_api_->vrtl_;
                    std::size_t vrtl_hash = dut_serialize.hash(
                        ccc); // use current sim cycle as hash seed -> this "encodes" the time into our hash

#if defined(DYNAMIC_SYSHASH_ENABLED)
                    std::size_t const &sys_hash = dyn_syshash_;
#else
#pragma GCC error "serial shash_diff not allowed for static syshashes!"
#endif // defined(DYNAMIC_SYSHASH_ENABLED)

                    dhash::Request req;
                    req.type_ = dhash::Request::type_t::CHECK_MODIFY_MRO;
                    req.payload_ = {
                        .sim_sys_hash_ = sys_hash,        ///< the hashed system state
                        .sim_vrtl_hash_ = vrtl_hash,      ///< the hashed vRTL
                        .sim_current_cycle_ = ccc,        ///< the current simulation cycle of the client
                        .sim_exp_nmb_ = experiment_number ///< the experiment number that sent the request.
                    };
                    // ========================================================================================================
                    // TODO: this will launch a blocking request. We might want to implement a timeout soon, for cases
                    // where the Dhash Server crashed or does not respond
                    LOG_INFO("[>req]:\n", req._to_string());
                    dhash::Response rsp = client.try_mro_blocking(req);
                    LOG_INFO("[<rsp]:\n", rsp._to_string());
                    switch (rsp.type_)
                    {
                    case dhash::Response::type_t::FOUND:
                    {
                        LOG_INFO("[rsp] found");
                        // Great, we have found a matching experiment in the DhashCache hosted by the Dhash Server
                        // make a last "sanity check" that we are not referencing ourself.
                        if (rsp.payload_.match_exp_nmb_ == experiment_number)
                        {
                            // Self-Reference can happen though since checkpoints can be so close together that the
                            // system hash did not change and the vrtl hash might still be 0 because RTL is masked. In
                            // these cases the best is to keep simulating since self-reference is illegal
                            continue;
                        }

                        dhash_hit_request_ = req;
                        dhash_hit_response_ = rsp;
                        return MuxEvent_type::CONVERGE_DHASH_HIT;
                    }
                    case dhash::Response::type_t::NOT_FOUND:
                    {
                        LOG_INFO("[rsp] not found");
                        continue; // try next checkpoint
                    }
                    case dhash::Response::type_t::MISMATCHING_ID:
                    {
                        LOG_INFO("[rsp] mismatch ids");
                        fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_DHASH_RESPONSE_VERIFICATION);
                        LOG_ERROR("[Dhash Client] Request/Response pair mismatching IDs:\nreq:\n:", req._to_string(),
                                  "\nrsp:\n", rsp._to_string());
                        return MuxEvent_type::CONVERGE_ERROR;
                    }
                    case dhash::Response::type_t::TIMEOUT: // TODO: not implemented yet!
                    {
                        LOG_INFO("[rsp] timeout");
                        fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_DHASH_SERVER_TIMEOUT);
                        LOG_ERROR("[Dhash Client] Request timeout\nreq:\n:", req._to_string());
                        return MuxEvent_type::CONVERGE_ERROR;
                    }
                    case dhash::Response::type_t::NONE:
                        LOG_INFO("[rsp] none");
                        [[fallthrough]];
                    case dhash::Response::type_t::INVALID_REQUEST:
                        LOG_INFO("[rsp] invalid request");
                        [[fallthrough]];
                    default:
                    {
                        fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_DHASH_REQUEST_INVALID);
                        LOG_ERROR("[Dhash Client] Invalid request\nreq:\n:", req._to_string());
                        return MuxEvent_type::CONVERGE_ERROR;
                    }
                    }

                    LOG_INFO("[2nd-CD] Hashes ccc[", std::to_string(fivpcore_.get_time<fivp::cc_t>()),
                             "]\t -> #sys_hash[", std::to_string(sys_hash), "]\t #vrtl_hash[",
                             std::to_string(vrtl_hash), "]");
                }
            }
            if (runtime_except)
                break; // some timeout error, we can also stop here.
#if defined(DEBUG)
            LOG_INFO("[2nd-CD] After progress from ccc[", std::to_string(fivpcore_.get_time<fivp::cc_t>()), "]");
#endif /*defined(DEBUG)*/

            LOG_INFO("[MSK]: Check checkpoint at cc[", std::to_string(ccc), "], (",
                     std::to_string(fivpcore_.get_time<double>()), ")");
            // restore the core binary into the reference core
            if (do_restore_refcore_from_checkpoint(cro_dir_ids.at(cro_id)) != 0)
            {
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_CHECKPOINT_RESTORE_UNKNOWN);
                return MuxEvent_type::CONVERGE_ERROR;
            }
            sc_core::wait(SC_ZERO_TIME); // settle for negedge

            // Generate vrtl_hashes
            std::vector<vrtlfi::td::UniqueElementTriplet> const &vrtl_diff_triplets =
                generate_runtime_mro<vRTLmod_diffAPI_t, false>(*(fi->diff_api_), ccc);

            bool micro_arch_equivalent = true; // µicro architecture equivalence flag
            bool MACRO_arch_equivalent = true; // MACRO architecture equivalence flag
            // search for the target ID entries in our list of MACRO targets
            for (const auto &mro_entry : vrtl_diff_triplets)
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
                if (MACRO_arch_equivalent)
                {
                    // restore the reference simulation syshash
                    std::size_t ref_sys_hash = 0;
                    std::ifstream in_syshash_file;
                    in_syshash_file.open((cro_dir_ids.at(cro_id) / "dyn_syshash.bin").string().c_str(),
                                         std::ifstream::binary | std::ifstream::in);
                    if (__LIKELY(in_syshash_file.is_open()))
                    {
                        in_syshash_file.read((char *)&ref_sys_hash, sizeof(ref_sys_hash));
                    }
                    // check whether system is faulty
#if defined(DYNAMIC_SYSHASH_ENABLED)
                    std::size_t const &sys_hash = dyn_syshash_;
#else
#pragma GCC error "serial shash_diff not allowed for static syshashes!"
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
                else
                {
                    // we can abstract away
                    return MuxEvent_type::CONVERGE_ISS;
                }
            }
            // else: diff in non-abstractable section: continue at RTL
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
// #undef DEBUG
} // namespace fivp

#endif /*__COMMON_MULTILEVEL_TRANSMUX_BHV_STATIC_IMPL_HPP__*/