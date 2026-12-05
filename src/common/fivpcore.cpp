// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// \file fivpcore.cpp
/// \date 2023-03-28
////////////////////////////////////////////////////////////////////////////////////////////////////

#include <systemc>
using namespace sc_core;
using namespace sc_dt;
#include <verilated.h>

#include "fivpcore.hpp"
#include "util/frontend.hpp"
#include "util/logger.hpp"

#include "proxyfabric.hpp"

#include "plugin/tlmtrace.hpp"
#include "plugin/posixfifotrace.hpp"

#include "util/config.hpp"
#include "util/h5_helper.hpp"

#include "multilevel/cpu_mux_structure.hpp"

#include "runtime/runtime_states.hpp"

#ifdef PERF_MEASUREMENT
#include "util/performance.hpp"
extern fivp::util::Performance_Measurements_Handler &__PERF__;
#endif

namespace fivp
{

const sc_time &FIVPCore::get_frequency(void) const
{
    return vp_->get_freq();
}

RuntimeExitManager_type FIVPCore::check_runtime_exit(void) const
{
    if (tlm_termination_requested())
    {
        if (!frontend().get_checkpoint_segment())
            set_simulation_event_flag(SimulationEventFlags::FINISHED_TLM_RANGE);
    }
    static RuntimeExitManager_type sticky_retrun_val{ RuntimeExitManager_type::UNDEF };
    if (__UNLIKELY(sticky_retrun_val != +RuntimeExitManager_type::UNDEF))
    {
        return sticky_retrun_val; // if this function has encountered anything before we make this anything sticky.
    }

    auto cc = get_time<fivp::cc_t>();
    auto ret = rtem_->eval(cc); // add the switch cycle here such that we are relative in timeout
                                // checks. NO don't do that we set the system c simulation type of
                                // which cc is derived from to the checkpoint when restoring it
    if (__UNLIKELY(ret == pf::plugin::Plugin::RET::EXCEPT))
    {
        switch (rtem_->get_state<RuntimeExitManager_Exception_type>())
        {
        case RuntimeExitManager_Exception_type::CLOCK_CYCLE_COUNTER:
            set_simulation_event_flag(SimulationEventFlags::RUNTIME_EXIT_MANAGER_MAX_CYCLE_COUNT);
            sticky_retrun_val = RuntimeExitManager_type::BREAK_TIME_OUT;
            break;
        case RuntimeExitManager_Exception_type::PROGRAM_COUNTER_DECODE:
            set_simulation_event_flag(SimulationEventFlags::RUNTIME_EXIT_MANAGER_PROGRAM_COUNTER_DECODE);
            sticky_retrun_val = RuntimeExitManager_type::BREAK_EXIT_CONDITION_MET;
            break;
        case RuntimeExitManager_Exception_type::INSTRUCTION_DATA_DECODE:
            set_simulation_event_flag(SimulationEventFlags::RUNTIME_EXIT_MANAGER_INSTRUCTION_DATA_DECODE);
            sticky_retrun_val = RuntimeExitManager_type::BREAK_EXIT_CONDITION_MET;
            break;
        case RuntimeExitManager_Exception_type::DETECTABLE_UNRECOVERABLE_FAULT:
            set_simulation_event_flag(SimulationEventFlags::RUNTIME_EXIT_DETECTABLE_UNRECOVERABLE_ERROR);
            sticky_retrun_val = RuntimeExitManager_type::BREAK_EXIT_CONDITION_MET;
            break;
        default:
            set_simulation_event_flag(SimulationEventFlags::ERROR_UNKNOWN_EXIT_MANAGER_EXCEPTION);
            util::logging::LOG_ERROR(
                "FIVPCore::check_runtime_exit() - Unrecognized Exit Condition signaled from RuntimeExitManager");
            sticky_retrun_val = RuntimeExitManager_type::ERROR;
            break;
        }
        return sticky_retrun_val;
    }
    if (tlm_termination_requested())
        return RuntimeExitManager_type::BREAK_EXIT_CONDITION_MET;
    return RuntimeExitManager_type::CONTINUE;
}

FastForwardEvent_type FIVPCore::fast_forward_wait_event_blocking(void) const
{
    if (fast_forward_event_queue_.empty())
    {
        // no event to consume so let's wait for one.
        sc_core::wait(get_fast_forward_get_event_ref());
    }
    auto e = fast_forward_event_queue_.front();
    fast_forward_event_queue_.pop();
    return e;
}

void FIVPCore::fast_forward_notify_event(ff_events_t event) const
{
    fast_forward_event_queue_.push(event);
    fast_forward_event_.notify();
}

MuxEvent_type FIVPCore::mux_wait_event_blocking(long long timout_cycles) const
{
    if (mux_event_queue_.empty())
    {
        if (timout_cycles >= 0)
        {
            auto timeout = get_frequency() * timout_cycles;
            auto &scevt = get_mux_event_ref();
            sc_core::wait(timeout, scevt);
            if (!scevt.triggered())
            {
                return MuxEvent_type::MUX_WAIT_TIMEOUT;
            }
        }
        else
        {
            // no event to consume so let's wait for one.
            sc_core::wait(get_mux_event_ref());
        }
    }
    auto e = mux_event_queue_.front();
    mux_event_queue_.pop();
    return e;
}

MuxEvent_type FIVPCore::mux_wait_event_nonblocking(void) const
{
    if (mux_event_queue_.empty())
    {
        return MuxEvent_type::NONE;
    }
    else
    {
        auto e = mux_event_queue_.front();
        mux_event_queue_.pop();
        return e;
    }
}

void FIVPCore::mux_event_notify(MuxEvent_type event) const
{
    // An intentional TLM stop must not discard an error already consumed by a
    // runtime callback before it transitions to END_OF_SIM.
    if (types::is_error(event))
        set_simulation_event_flag(SimulationEventFlags::ERROR_UNKNOWN_CPU_MUX_ERROR);
    mux_event_queue_.push(event);
    mux_event_.notify();
}

MainSimulationReturn_type FIVPCore::final(void) /* override ProxyRuntime::final() */
{
    bool pending_error = false;
    if (tlm_termination_requested())
    {
        set_simulation_event_flag(SimulationEventFlags::FINISHED_TLM_RANGE);
        check_runtime_exit(); // retain any simultaneous instruction/timeout/error reason
    }

    // A configured stop can preempt the direct-RTL warmup thread (for example,
    // TLM completion before its requested trigger). That is not an injected run.
    if (!frontend().get_reference_run_active() && !frontend().get_fi_config_path().empty() && fi_ &&
        fi_->get_injection_status() != +FaultInjection_Status::INJECTED)
    {
        set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
        pending_error = true;
        util::logging::LOG_ERROR("FIVPCore::final() - requested fault injection did not complete");
    }

    // broadcast stop
    cpu_mux_->notify();          // to etiss possibly still waiting somewhere
    sc_core::wait(SC_ZERO_TIME); // wait for a delta cycle. In this frame all synced threads within FIVP must resolve
                                 // their open ends!

    // possibly wait for any further wrap ups, aka. wait for EOS or ERROR state
    while (true)
    {
        auto s = get_current_state();
        if (s == +runtime::RuntimeState::type_t::ERROR)
        {
            pending_error |= true;
            break;
        }
        else if (s == +runtime::RuntimeState::type_t::END_OF_SIM)
        {
            break;
        }
        else
        {
            sc_core::wait(SC_ZERO_TIME);
        }
    }

    // consume all outstanding messages
    while (true)
    {
        sc_core::wait(SC_ZERO_TIME);
        if (mux_event_queue_.empty())
            break;
        auto nb = mux_wait_event_nonblocking();
        if (nb != +MuxEvent_type::NONE)
        {
            if (types::is_error(nb))
            {
                pending_error |= true;
                util::logging::LOG_ERROR("Cleanup: Unprocessed Event - ", nb._to_string());
            }
            else
            {
                util::logging::LOG_WARNING("Cleanup: Unprocessed Event - ", nb._to_string());
            }
        }
    }

    bool rtem_error = false;
    // consume the RuntimeExitManager state
    switch (rtem_->get_state<RuntimeExitManager_Exception_type>())
    {
    case RuntimeExitManager_Exception_type::CLOCK_CYCLE_COUNTER:
        break;
    case RuntimeExitManager_Exception_type::DETECTABLE_UNRECOVERABLE_FAULT:
        [[fallthrough]];
    case RuntimeExitManager_Exception_type::PROGRAM_COUNTER_DECODE:
        [[fallthrough]];
    case RuntimeExitManager_Exception_type::INSTRUCTION_DATA_DECODE:
        break;
    case RuntimeExitManager_Exception_type::NONE:
    {
        auto flags = get_simulation_event_flags();
        if (static_cast<int64_t>(flags) < 0)
        {
            // Error paths such as checkpoint reference failures may terminate without a dedicated
            // RuntimeExitManager reason. The simulation event flags already carry the root cause.
        }
        else if (flags & (+SimulationEventFlags::FINISHED_MASKED | +SimulationEventFlags::FINISHED_DIFF_MASKED |
                          +SimulationEventFlags::FINISHED_DHASH_HIT | +SimulationEventFlags::FINISHED_TLM_RANGE |
                          +SimulationEventFlags::CHECKPOINT_SEGMENT_CAPTURED))
        {
            // Masked completion and configured TLM-range stops are intentional early exits;
            // no instruction/PC RuntimeExitManager condition is required.
        }
        else if ((flags & +SimulationEventFlags::FINISHED_ISS))
        {
            if (flags & (+SimulationEventFlags::RUNTIME_EXIT_MANAGER_ISS_SIGNALED_FINISHED |
                         +SimulationEventFlags::RUNTIME_EXIT_MANAGER_ISS_SIGNALED_TERMINATION))
            {
                // all good ISS did it
            }
            else
            {
                set_simulation_event_flag(SimulationEventFlags::ERROR_UNKNOWN_EXIT_MANAGER_EXCEPTION);
                rtem_error |= true;
                util::logging::LOG_ERROR("FIVPCore::final() - ISS: No clean exit from RuntimeExitManager");
            }
            // could be here without Terminator's cause, e.g., ETISS while(1) or 'ebreak' detection. So check the
            // TerminationPlugin
        }
        else if ((flags & +SimulationEventFlags::FINISHED_RTL))
        {
            set_simulation_event_flag(SimulationEventFlags::ERROR_UNKNOWN_EXIT_MANAGER_EXCEPTION);
            rtem_error |= true;
            util::logging::LOG_ERROR("FIVPCore::final() - RTL: No clean exit from RuntimeExitManager");
        }
        else
        {
            set_simulation_event_flag(SimulationEventFlags::ERROR_UNKNOWN_EXIT_MANAGER_EXCEPTION);
            rtem_error |= true;
            util::logging::LOG_ERROR("FIVPCore::final() - UNKOWN LEVEL: No clean exit from RuntimeExitManager");
        }
    }
    break;
    default:
        rtem_error |= true;
        util::logging::LOG_ERROR(
            "FIVPCore::check_runtime_exit() - Unrecognized Exit Condition left in RuntimeExitManager");
    }

    if (!pending_error && !rtem_error && static_cast<int64_t>(get_simulation_event_flags()) >= 0 &&
        !cpu_mux_->capture_terminal_state())
    {
        pending_error = true;
        set_simulation_event_flag(SimulationEventFlags::ERROR_SIMULATION_DATA_CORRUPTED);
        util::logging::LOG_ERROR("FIVPCore::final() - terminal state capture failed");
    }

    typedef struct __attribute__((packed, aligned(4))) raw_payload_data_t
    {
        int8_t main_res_;
        int64_t sim_flags_;
        uint64_t final_cc_;
        uint64_t final_pc_faulty_;
        uint64_t final_pc_shadow_;
        uint64_t final_pc_iss_;
        uint8_t final_pc_iss_valid_;
    } raw_payload_data_t;

    for (auto &it : epilogues_)
    {
        if (it->flush_if(get_simulation_event_flags()))
        {
            util::logging::LOG_ERROR("Failed to flush Epilogue!");
            pending_error |= true;
            set_simulation_event_flag(SimulationEventFlags::ERROR_SIMULATION_DATA_CORRUPTED);
        }
    }

    {
        auto sim_res_handler = util::H5_DatasetHelper<raw_payload_data_t>{ frontend().get_h5_out_file(),
                                                                           frontend().get_h5_out_group(), "res" };
        sim_res_handler.init_base_element_type(
            [&](H5::CompType &h5_element_t) -> int
            {
                h5_element_t.insertMember("main_ret", HOFFSET(raw_payload_data_t, main_res_),
                                          H5::PredType::NATIVE_INT8);
                h5_element_t.insertMember("sim_flags", HOFFSET(raw_payload_data_t, sim_flags_),
                                          H5::PredType::NATIVE_INT64);
                h5_element_t.insertMember("final_cc", HOFFSET(raw_payload_data_t, final_cc_),
                                          H5::PredType::NATIVE_UINT64);
                h5_element_t.insertMember("final_pc_faulty", HOFFSET(raw_payload_data_t, final_pc_faulty_),
                                          H5::PredType::NATIVE_UINT64);
                h5_element_t.insertMember("final_pc_shadow", HOFFSET(raw_payload_data_t, final_pc_shadow_),
                                          H5::PredType::NATIVE_UINT64);
                h5_element_t.insertMember("final_pc_iss", HOFFSET(raw_payload_data_t, final_pc_iss_),
                                          H5::PredType::NATIVE_UINT64);
                h5_element_t.insertMember("final_pc_iss_valid", HOFFSET(raw_payload_data_t, final_pc_iss_valid_),
                                          H5::PredType::NATIVE_UINT8);
                return 0;
            });
        auto pcs = cpu_mux_->get_cpus_program_counters();
        const bool iss_pc_valid = pcs.size() > 2 && frontend().get_boot_mode() != +Boot_type::NONE;
        raw_payload_data_t x{
            .main_res_ = static_cast<int8_t>(+MainSimulationReturn_type::OK),
            .sim_flags_ = static_cast<int64_t>(get_simulation_event_flags()),
            .final_cc_ = static_cast<uint64_t>(get_time<cc_t>()),
            .final_pc_faulty_ = pcs.at(0).second,
            .final_pc_shadow_ = pcs.at(1).second,
            .final_pc_iss_ = iss_pc_valid ? pcs.at(2).second : uint64_t{ 0 },
            .final_pc_iss_valid_ = static_cast<uint8_t>(iss_pc_valid),
        };
        if (pending_error)
        {
            x.main_res_ = +MainSimulationReturn_type::SIMULATION_ERROR;
        }
        sim_res_handler.write(x);
        sim_res_handler.flush();
    }

    vp_->final();
    etiss::shutdown();

#ifdef PERF_MEASUREMENT
    __PERF__.epilogue().stop();
    auto perf_res_handler = util::H5_DatasetHelper<util::Performance_Measurements_Handler::raw_payload_data_t>{
        frontend().get_h5_out_file(), frontend().get_h5_out_group(), "perf"
    };
    __PERF__.init_h5_writer(perf_res_handler);
    perf_res_handler.write(__PERF__.get());
    perf_res_handler.flush();
#endif

    if (pending_error)
    {
        return MainSimulationReturn_type::SIMULATION_ERROR;
    }
    return (static_cast<int64_t>(get_simulation_event_flags()) < 0) ? MainSimulationReturn_type::SIMULATION_ERROR
                                                                    : MainSimulationReturn_type::OK;
}

FIVPCore::FIVPCore() {}

void FIVPCore::setup(void) {}

bool FIVPCore::cleanup_wait_blocking(void) const
{
    int trys = 100;
    while (/*cpu_mux_->get_iss_cpu().get_core()->is_main_mutex_locked() && */ trys-- > 0)
    {
        sc_core::wait(SC_ZERO_TIME);
    }
    return trys > 0;
}

void FIVPCore::prepare_iss(void) const
{
    // here we remove everything unecessary to have fast converge ISS
    // cpu_mux_->remove_iss_switchplugin(); // runs into deadlock because ETISS mutex locked after starting sim loop.
}

void FIVPCore::stim_fi(void) const
{
    fi_->cycle_accuracte_callback(ProxyRuntime::get_time_ps());
}

// ProxyRuntime vmethods:
void FIVPCore::clock_spin(unsigned int num) const
{
    static auto freq_half = vp_->get_freq() / 2;
    for (; num > 0; --num)
    {
        if (__UNLIKELY(!sc_end_of_simulation_invoked()))
        {
            vp_->clk_.write(1);
            // sc_start(freq_ / 2);
            wait(freq_half);
            vp_->clk_.write(0);
            // sc_start(freq_ / 2);
            wait(freq_half);
        }
    }
}

bool FIVPCore::warm_up_postition_reached(void) const
{
    auto cc = get_time<cc_t>();
    return cc >= switch_cycle_;
}
bool FIVPCore::fault_injection_pending(void) const
{
    return fi_ ? !injection_success() : false;
}
bool FIVPCore::injection_postition_reached(void) const
{
    /*
    cc_t cc = get_time<cc_t>();
    cc_t eacc = fi_ ? fi_->get_time_earliest_action() : static_cast<cc_t>(-1);
    return cc >= eacc;
    */
    return false;
}
bool FIVPCore::injection_success(void) const
{
    /*
    cc_t cc = get_time<cc_t>();
    cc_t lacc = fi_ ? fi_->get_time_latest_action() : static_cast<cc_t>(-1);
    cc_t done = fi_ ? fi_->jobs_applied() : false;
    return cc >= lacc && done;
    */
    return fi_->check_injection_status() == +FaultInjection_Status::INJECTED;
}

ISS_RuntimeExitManager const *FIVPCore::createISSRuntimeExitManager(std::list<uint64_t> const &addrs)
{
    if (!cpu_mux_)
    {
        set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION_SETUP);
        util::logging::LOG_FATAL(
            "FIVPCore::createRuntimeExitManager() - CPUs must be setup before adding Runtime Exit Managers!");
    }

    iss_rtem_ = std::make_shared<ISS_RuntimeExitManager>(*this);
    for (auto const &it : addrs)
    {
        auto plugin = iss_rtem_->add_terminator(it);
        cpu_mux_->get_iss_cpu().get_core()->addPlugin(plugin);
    }
    cpu_mux_->get_iss_cpu().get_core()->addPlugin(iss_rtem_);

    // set signaling callback
    cpu_mux_->get_iss_cpu().set_terminate_callback(
        [&](etiss_sc::CPU::CPUStatus status) -> void
        {
            switch (status)
            {
            case etiss_sc::CPU::CPUStatus::ACTIVE:
                mux_event_notify(MuxEvent_type::ISS_CPU_ACTIVE);
                break;
            case etiss_sc::CPU::CPUStatus::FINISHED:
                set_simulation_event_flag(SimulationEventFlags::RUNTIME_EXIT_MANAGER_ISS_SIGNALED_FINISHED);
                mux_event_notify(MuxEvent_type::ISS_CPU_FINISHED);
                break;
            case etiss_sc::CPU::CPUStatus::STUCK:
                set_simulation_event_flag(SimulationEventFlags::RUNTIME_EXIT_MANAGER_MAX_CYCLE_COUNT);
                set_simulation_event_flag(SimulationEventFlags::RUNTIME_EXIT_MANAGER_ISS_SIGNALED_TERMINATION);
                mux_event_notify(MuxEvent_type::ISS_CPU_MEMORY_INTERFACE_STUCK);
                break;
            case etiss_sc::CPU::CPUStatus::TERMINATED:
                set_simulation_event_flag(SimulationEventFlags::RUNTIME_EXIT_MANAGER_ISS_SIGNALED_TERMINATION);
                mux_event_notify(MuxEvent_type::ISS_CPU_TERMINATE);
                break;
            }
        });

    return iss_rtem_.get();
}

void FIVPCore::write_diff_mask_reference(mro_id_t const &mro_id) const
{
    if (mro_id.target_id_ == static_cast<uint16_t>(-1))
    {
        util::logging::LOG_FATAL(
            "CpuMultiplexerBehavior::prepare_finish_mask_ref() called with invalid lookup mask reference object. "
            "Most likely we did not really find a matching candiate in try_diff_mask() before ending up here!");
    }
    else
    {
        util::logging::LOG_OBLIGAT("Experiment is equivalent at simulation cycle [", std::to_string(mro_id.inj_cycle_),
                                   "]to:\n  -target[", std::to_string(mro_id.target_id_), "]\n  -inj_bit[",
                                   std::to_string(mro_id.inj_bit_), "]\n  -inj_cycle[",
                                   std::to_string(mro_id.inj_cycle_), "]");

        auto dmr_res_handler =
            util::H5_DatasetHelper<mro_id_t>{ frontend().get_h5_out_file(), frontend().get_h5_out_group(), "dmr" };
        dmr_res_handler.init_base_element_type(
            [&](H5::CompType &h5_element_t) -> int
            {
                h5_element_t.insertMember("tid", HOFFSET(mro_id_t, target_id_), H5::PredType::NATIVE_UINT16);
                h5_element_t.insertMember("ibit", HOFFSET(mro_id_t, inj_bit_), H5::PredType::NATIVE_UINT16);
                h5_element_t.insertMember("icc", HOFFSET(mro_id_t, inj_cycle_), H5::PredType::NATIVE_UINT64);
                h5_element_t.insertMember("scc", HOFFSET(mro_id_t, sim_clock_cycle_), H5::PredType::NATIVE_UINT64);
                return 0;
            });
        dmr_res_handler.write(mro_id);
    }
}

#if defined(DHASH_ENABLED)
void FIVPCore::write_dhash_reference(dhash::Request const &hit_request, dhash::Response const &hit_response) const
{
    util::logging::LOG_INFO("Write DHASH reference result\nExperiment ID[",
                            std::to_string(hit_request.payload_.sim_exp_nmb_), "] at CC[",
                            std::to_string(hit_request.payload_.sim_current_cycle_),
                            "] is equivalent to\nExperiment ID[", std::to_string(hit_response.payload_.match_exp_nmb_),
                            "] at CC[", std::to_string(hit_response.payload_.match_sim_cycle_), "]");

    auto dhash_res_handler =
        util::H5_DatasetHelper<dhash_id_t>{ frontend().get_h5_out_file(), frontend().get_h5_out_group(), "dhash" };

    dhash_res_handler.init_base_element_type(
        [&](H5::CompType &h5_element_t) -> int
        {
            h5_element_t.insertMember("match_exp_id", HOFFSET(dhash_id_t, match_exp_id), H5::PredType::NATIVE_UINT64);
            h5_element_t.insertMember("match_exp_cycle", HOFFSET(dhash_id_t, match_exp_cycle),
                                      H5::PredType::NATIVE_UINT64);
            h5_element_t.insertMember("sim_cycle", HOFFSET(dhash_id_t, sim_cycle), H5::PredType::NATIVE_UINT64);
            return 0;
        });

    dhash_id_t x{ .match_exp_id = hit_response.payload_.match_exp_nmb_,
                  .match_exp_cycle = hit_response.payload_.match_sim_cycle_,
                  .sim_cycle = hit_request.payload_.sim_current_cycle_ };
    dhash_res_handler.write(std::move(x));
}
#endif

std::map<fivp::cc_t, std::filesystem::path> const &FIVPCore::get_legal_cro_ids(void) const
{
    static std::map<fivp::cc_t, std::filesystem::path> cro_id_map;
    if (cro_id_map.empty())
    {
        std::filesystem::path cro_path{ frontend().get_cro_path() };
        auto pc_bin_fpath = cro_path / "pc.bin";
        if (!std::filesystem::exists(pc_bin_fpath)) // pc.bin does not exist so let's assume we were given a specific
        // set of CRO try to find it in the parent directory
        {
            cro_path = cro_path / "..";
        }
        for (auto const &dir_entry : std::filesystem::directory_iterator{ cro_path })
        {
            auto checkpoint_id_str = dir_entry.path().filename().string();
            long long id = -1;
            try
            {
                id = boost::lexical_cast<long long>(checkpoint_id_str);
            }
            catch (boost::bad_lexical_cast &e)
            {
                util::logging::LOG_WARNING("FIVPCore::get_legal_cro_ids Checkpoint Reference Object (CRO) "
                                           "id iterator [",
                                           dir_entry.path().string(), "] not a checkpoint directory! Will be ignored.");
                continue;
            }
            cro_id_map[id] = dir_entry;
        }
    }
    return cro_id_map;
}

} // namespace fivp
