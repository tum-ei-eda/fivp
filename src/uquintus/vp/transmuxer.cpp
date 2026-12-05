// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "vp/transmuxer.h"
#include "fivpcore.hpp"
#include "multilevel/fault_injector.hpp"
#include "multilevel/mut_struct_impl.hpp"
#include "multilevel/mut_bhv_impl.hpp"
#include "Vuquintus_vrtlmod_diffapi.hpp"
#include "util/logging.hpp"
#include <algorithm>
#include <stdexcept>

TransMuxer::TransMuxer(sc_module_name name_, etiss_sc::CPUParams &&params, fivp::FIVPCore const &core)
    : fivp::CpuMultiplexerBehavior(core)
    , mux_struct_t(name_, std::move(params))
    , vrtl_core_(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.", PP_TO_STR(FIVP_RTL_TOP_NAME)))
    , vrtl_ref_core_(
          fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.", PP_TO_STR(FIVP_RTL_TOP_NAME)))
{
    if (core.frontend().get_boot_mode() == +Boot_type::FAST_FORWARD_ISS ||
        core.frontend().get_converge_mode() == +Converge_type::TEST_SWITCHUP)
        XREPORT_FATAL("Uquintus supports RTL/checkpoint boot and masking; ISS migration is unavailable");
    if (core.frontend().get_boot_mode() == +Boot_type::NONE &&
        core.frontend().get_converge_mode() != +Converge_type::NONE)
        XREPORT_FATAL("Uquintus checkpoint masking requires CHECKPOINT boot");
    add_cpu<RTLCPU, rtl_signals_t>(FAULTY_RTL_CPU_NAME,
                                   etiss_sc::make_cpu_params_struct(cpu_params_, FAULTY_RTL_CPU_NAME), core);
    add_cpu<RTLCPU, rtl_signals_t>(REFERENCE_RTL_CPU_NAME,
                                   etiss_sc::make_cpu_params_struct(cpu_params_, REFERENCE_RTL_CPU_NAME), core);
    add_cpu<ISSCPU, iss_signals_t>(ISS_CPU_NAME, etiss_sc::make_cpu_params_struct(cpu_params_, ISS_CPU_NAME), core);
    switch_status_ = core.frontend().get_boot_mode() == +Boot_type::CHECKPOINT ? SwitchStatus::fast_forward_checkpoint
                                                                               : SwitchStatus::test_active;
    SC_METHOD(forward_clk);
    sensitive << clk_i_ << clock_mode_changed_;
    SC_METHOD(forward_rst);
    sensitive << rst_i_;
    if (core.frontend().get_boot_mode() == +Boot_type::CHECKPOINT)
    {
        SC_THREAD(start_checkpoint_rtl);
    }
    else
    {
        SC_THREAD(start_direct_rtl);
    }
}

void TransMuxer::start_direct_rtl()
{
    get_faulty_signals().switch_and_tandem_enable_.write(true);
    get_reference_signals().switch_and_tandem_enable_.write(true);
    run_direct_rtl([this] { return wait_event_syncedfivp(clk_i_.negedge_event()); },
                   [this]
                   {
                       // Release reference replay waiters when verified injection switches
                       // to faulty-only completion, before publishing CONVERGE_RTL.
                       for (auto &responses : reference_responses_)
                           responses.clear();
                       response_available_.notify(SC_ZERO_TIME);
                   });
}

void TransMuxer::setup()
{
    mux_struct_t::setup<VRTLMODAPI, VRTLMODAPI_DIFF>(get_faultyRTL_cpu().rtl_, fivpcore_, *this,
                                                     get_referenceRTL_cpu().rtl_);
    auto bind = [this](const char *name, auto instr, auto data, auto dbg_instr, auto dbg_data)
    {
        auto &s = *cpus_sockets_.at(name);
        s.instr_sock_t_.register_b_transport(this, instr);
        s.data_sock_t_.register_b_transport(this, data);
        s.instr_sock_t_.register_transport_dbg(this, dbg_instr);
        s.data_sock_t_.register_transport_dbg(this, dbg_data);
    };
    bind(FAULTY_RTL_CPU_NAME, &TransMuxer::b_transport_instr_faulty, &TransMuxer::b_transport_data_faulty,
         &TransMuxer::transport_dbg_instr_faulty, &TransMuxer::transport_dbg_data_faulty);
    bind(REFERENCE_RTL_CPU_NAME, &TransMuxer::b_transport_instr_reference, &TransMuxer::b_transport_data_reference,
         &TransMuxer::transport_dbg_instr_reference, &TransMuxer::transport_dbg_data_reference);
    bind(ISS_CPU_NAME, &TransMuxer::b_transport_instr_iss, &TransMuxer::b_transport_data_iss,
         &TransMuxer::transport_dbg_instr_iss, &TransMuxer::transport_dbg_data_iss);
}

void TransMuxer::setupDMI(uint64_t)
{
    // No ISS executes and the memory bridges use blocking transports. DMI must not
    // bypass peripheral access tracing or the reference response replay.
}
bool TransMuxer::get_direct_mem_ptr_instr(tlm::tlm_generic_payload &, tlm::tlm_dmi &)
{
    return false;
}
bool TransMuxer::get_direct_mem_ptr_data(tlm::tlm_generic_payload &, tlm::tlm_dmi &)
{
    return false;
}

void TransMuxer::forward_clk()
{
    if (switch_status_ == SwitchStatus::fast_forward_checkpoint)
        return;
    get_faulty_signals().clk_.write(clk_i_.read());
    get_reference_signals().clk_.write(switch_status_ != SwitchStatus::converge_rtl && clk_i_.read());
}
void TransMuxer::forward_rst()
{
    get_faulty_signals().rst_.write(rst_i_.read());
    get_reference_signals().rst_.write(rst_i_.read());
    get_iss_signals().rst_.write(rst_i_.read());
}
std::vector<std::pair<std::string, uint64_t>> TransMuxer::get_cpus_program_counters() const
{
    return { { FAULTY_RTL_CPU_NAME, vrtl_core_.IP.read() }, { REFERENCE_RTL_CPU_NAME, vrtl_ref_core_.IP.read() } };
}
void TransMuxer::log_core_flags(fivp::CPUStructBase const *core) const
{
    auto const *state = dynamic_cast<VRTLCoreStruct const *>(core);
    if (state)
        fivp::util::logging::LOG_DEBUG("Uquintus architectural next PC: ", TO_HEXSTR_0x64(state->IP.read()));
}

void TransMuxer::transport_faulty(tlm::tlm_generic_payload &gp, sc_time &delay, unsigned channel)
{
    const auto address = gp.get_address();
    const auto &memory = fivpcore_.getMem()->params_;
    if (address < memory.base_addr_ || address - memory.base_addr_ >= memory.size_ ||
        gp.get_data_length() > memory.size_ - (address - memory.base_addr_))
        peripheral_access_seen_ = true;
    if (channel == 0)
        (*instr_sock_i_)->b_transport(gp, delay);
    else
        (*data_sock_i_)->b_transport(gp, delay);
#if defined(DHASH_ENABLED) && defined(DYNAMIC_SYSHASH_ENABLED)
    syshash_combine_transaction(gp);
#endif
#if defined(SYS_DIFF)
    trace_def_address(gp);
#endif
    if (switch_status_ == SwitchStatus::converge_rtl || !systeminterface_faulty_and_reference_aligned_)
        return;
    Response response{ address, gp.get_command(),         gp.get_streaming_width(), {},
                       {},      gp.get_response_status(), sc_time_stamp() + delay };
    if (gp.get_data_length())
        response.data.assign(gp.get_data_ptr(), gp.get_data_ptr() + gp.get_data_length());
    if (gp.get_byte_enable_ptr() && gp.get_byte_enable_length())
        response.byte_enable.assign(gp.get_byte_enable_ptr(), gp.get_byte_enable_ptr() + gp.get_byte_enable_length());
    reference_responses_[2 * channel + (gp.is_write() ? 1 : 0)].push_back(std::move(response));
    response_available_.notify(SC_ZERO_TIME);
}
void TransMuxer::replay_reference(tlm::tlm_generic_payload &gp, sc_time &delay, unsigned channel)
{
    auto &responses = reference_responses_[2 * channel + (gp.is_write() ? 1 : 0)];
    while (responses.empty() && systeminterface_faulty_and_reference_aligned_ &&
           switch_status_ != SwitchStatus::converge_rtl && !fivpcore_.done())
        wait(response_available_ | e_sync_fivp | clk_i_.negedge_event());
    if (responses.empty() || !systeminterface_faulty_and_reference_aligned_ ||
        switch_status_ == SwitchStatus::converge_rtl || fivpcore_.done())
    {
        gp.set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
        return;
    }
    auto response = std::move(responses.front());
    responses.pop_front();
    bool equal = response.address == gp.get_address() && response.command == gp.get_command() &&
                 response.streaming_width == gp.get_streaming_width() && response.data.size() == gp.get_data_length() &&
                 response.byte_enable.size() == (gp.get_byte_enable_ptr() ? gp.get_byte_enable_length() : 0);
    if (equal && !response.byte_enable.empty())
        equal = std::equal(response.byte_enable.begin(), response.byte_enable.end(), gp.get_byte_enable_ptr());
    if (equal && gp.is_write())
        equal = std::equal(response.data.begin(), response.data.end(), gp.get_data_ptr());
    if (!equal)
    {
        systeminterface_faulty_and_reference_aligned_ = false;
        gp.set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
        response_available_.notify(SC_ZERO_TIME);
        return;
    }
    if (gp.is_read())
        std::copy(response.data.begin(), response.data.end(), gp.get_data_ptr());
    gp.set_response_status(response.status);
    // Preserve annotated target latency too: receiving the same bytes early
    // would make the reference pipeline diverge before any fault is injected.
    delay = response.ready > sc_time_stamp() ? response.ready - sc_time_stamp() : SC_ZERO_TIME;
}
void TransMuxer::b_transport_data_reference(tlm::tlm_generic_payload &gp, sc_time &delay)
{
    replay_reference(gp, delay, 1);
}
void TransMuxer::b_transport_data_faulty(tlm::tlm_generic_payload &gp, sc_time &delay)
{
    transport_faulty(gp, delay, 1);
}
void TransMuxer::b_transport_instr_faulty(tlm::tlm_generic_payload &gp, sc_time &delay)
{
    transport_faulty(gp, delay, 0);
}
void TransMuxer::b_transport_instr_reference(tlm::tlm_generic_payload &gp, sc_time &delay)
{
    replay_reference(gp, delay, 0);
}
void TransMuxer::b_transport_instr_iss(tlm::tlm_generic_payload &, sc_time &)
{
    XREPORT_FATAL("Uquintus direct RTL mode must not execute its dormant ISS");
}
void TransMuxer::b_transport_data_iss(tlm::tlm_generic_payload &, sc_time &)
{
    XREPORT_FATAL("Uquintus direct RTL mode must not execute its dormant ISS");
}
unsigned TransMuxer::transport_dbg_instr_faulty(tlm::tlm_generic_payload &gp)
{
    return (*instr_sock_i_)->transport_dbg(gp);
}
unsigned TransMuxer::transport_dbg_data_faulty(tlm::tlm_generic_payload &gp)
{
    return (*data_sock_i_)->transport_dbg(gp);
}
unsigned TransMuxer::transport_dbg_instr_reference(tlm::tlm_generic_payload &gp)
{
    return transport_dbg_instr_faulty(gp);
}
unsigned TransMuxer::transport_dbg_data_reference(tlm::tlm_generic_payload &gp)
{
    return transport_dbg_data_faulty(gp);
}
unsigned TransMuxer::transport_dbg_instr_iss(tlm::tlm_generic_payload &gp)
{
    return transport_dbg_instr_faulty(gp);
}
unsigned TransMuxer::transport_dbg_data_iss(tlm::tlm_generic_payload &gp)
{
    return transport_dbg_data_faulty(gp);
}

void TransMuxer::advance_simulation()
{
    wait_event_syncedfivp(clk_i_.negedge_event());
}
void TransMuxer::advance_simulation_pos_edge()
{
    wait_event_syncedfivp(clk_i_.posedge_event());
}
MuxEvent_type TransMuxer::do_switch_down()
{
    return MuxEvent_type::MUX_SWITCH_ERROR;
}
MuxEvent_type TransMuxer::prepare_finish_iss()
{
    return MuxEvent_type::CONVERGE_ERROR;
}

void TransMuxer::prepare_finish_rtl()
{
    CpuMultiplexerBehavior::prepare_finish_rtl();
    clock_mode_changed_.notify(SC_ZERO_TIME);
    for (auto &responses : reference_responses_)
        responses.clear();
    response_available_.notify(SC_ZERO_TIME);
}

void TransMuxer::start_checkpoint_rtl()
{
    if (!switch_system_)
    {
        fivpcore_.mux_event_notify(MuxEvent_type::MUX_SWITCH_ERROR);
        return;
    }
    if (fivpcore_.frontend().get_checkpoint_segment())
    {
        run_checkpoint_segment();
        return;
    }
    if (!fivpcore_.frontend().get_reference_run_active())
    {
        const std::filesystem::path path(fivpcore_.frontend().get_cro_path());
        // An explicitly requested checkpoint must never silently become a cold
        // boot when the generic CRO selector sees a missing legacy file.
        if (!std::filesystem::exists(path / "pc.bin") && switch_system_->switch_uid_.uid_ == 0)
        {
            fivp::util::logging::LOG_ERROR("Explicit Uquintus checkpoint is incomplete: ", path.string());
            fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_CHECKPOINT_RESTORE_UNKNOWN);
            fivpcore_.mux_event_notify(MuxEvent_type::MUX_SWITCH_ERROR);
            return;
        }
    }
    // Invoke the same boot/injection/convergence lifecycle as the ETISS coroutine.
    // The ISS remains dormant and cannot consume instructions or peripheral reads.
    switch_system_->occurence_ = 0;
    fivp::SwitchSystemRoutine lifecycle(*this, switch_system_, fivpcore_);
    lifecycle.execute();
}
