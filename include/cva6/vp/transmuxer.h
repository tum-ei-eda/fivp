// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cva6/vp/transmuxer.h
/// @date 2023-11-20
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __CVA6_VP_TransMuxer_H_
#define __CVA6_VP_TransMuxer_H_

#include <systemc>
using namespace sc_core;
using namespace sc_dt;

// #include "multilevel/cpu_mux.hpp"
#include "multilevel/cpu_mux_structure.hpp"
#include "multilevel/cpu_mux_behavior.hpp"
#include "multilevel/switch_system.hpp"

#include <memory>
#include <queue>
#include <deque>
#include <vector>
#include <array>
#include "tlm_utils/simple_initiator_socket.h"
#include "tlm_utils/simple_target_socket.h"

#include "etiss-sc/tlm/generic/cpu.h"
// #include "jit/Arch/RISCV/RISCV.h"
#include "Vcva6.h"

#include "util/types.hpp"

#include "etiss-sc/utils/xreport.hpp"

#include "rtlcpu.h"
#include "rmap.h"

namespace fivp
{
class FIVPCore;
}

class TransMuxer : public fivp::CpuMultiplexerBehavior,
                   public fivp::CpuMultiplexerStructure</*TLM_PARENT_T:*/ TransMuxer,
                                                        /*N_CPU:*/ 3, N_IRQ_LINES>
{
    SC_HAS_PROCESS(TransMuxer);

    typedef fivp::CpuMultiplexerStructure</*TLM_PARENT_T:*/ TransMuxer, /*N_CPU:*/ 3, N_IRQ_LINES> mux_struct_t;
    typedef fivp::mux_rtlcpu_ports_t<N_IRQ_LINES, N_BOOT_ADDR_BITS> rtl_signals_t;
    typedef fivp::mux_cpu_ports_t<N_IRQ_LINES> iss_signals_t;

    typedef RTLCPU rtl_cpu_t;

    // Separate read/write queues match AXI's independent channels. Only the
    // faulty DUT touches external devices; the reference receives the same
    // completed response without repeating volatile reads or writes.
    struct Response
    {
        uint64_t address;
        tlm::tlm_command command;
        unsigned streaming_width;
        std::vector<uint8_t> data, byte_enable;
        tlm::tlm_response_status status;
    };
    std::array<std::deque<Response>, 2> reference_responses_;
    sc_core::sc_event response_available_;
    void start_direct_rtl();
    void replay_reference(tlm::tlm_generic_payload &gp);
    // No macro/micro convergence shortcut: CVA6 caches, FPRs and external AXI state
    // remain part of the RTL execution until a validated switch implementation exists.
    std::list<std::string> const isa_regs_{};
    std::vector<unsigned> get_CSRs(void) const override
    {
        std::vector<unsigned> ids;
        for (const auto &entry : vrtl_core_.CSR)
            ids.push_back(entry.first);
        return ids;
    }

    rtl_cpu_t &get_faultyRTL_cpu(void) { return *dynamic_cast<rtl_cpu_t *>(cpus_.at(FAULTY_RTL_CPU_NAME).get()); }
    rtl_cpu_t &get_referenceRTL_cpu(void) { return *dynamic_cast<rtl_cpu_t *>(cpus_.at(REFERENCE_RTL_CPU_NAME).get()); }

    rtl_signals_t &get_faulty_signals(void)
    {
        return *dynamic_cast<rtl_signals_t *>(cpus_ports_.at(FAULTY_RTL_CPU_NAME).get());
    }
    rtl_signals_t &get_reference_signals(void)
    {
        return *dynamic_cast<rtl_signals_t *>(cpus_ports_.at(REFERENCE_RTL_CPU_NAME).get());
    }
    iss_signals_t &get_iss_signals(void) { return *dynamic_cast<iss_signals_t *>(cpus_ports_.at(ISS_CPU_NAME).get()); }
    // etiss_sc::CPU &get_iss_cpu(void) { return *dynamic_cast<etiss_sc::CPU *>(cpus_.at(ISS_CPU_NAME).get()); }
    // etiss::VirtualStruct &get_iss_virtualstruct(void) { return *get_iss_cpu().get_core_struct(); }

    std::vector<std::pair<std::string, uint64_t>> get_cpus_program_counters(void) const override;

  public:
    TransMuxer(sc_module_name const name, etiss_sc::CPUParams &&cpu_params, fivp::FIVPCore const &fivpcore);
    virtual ~TransMuxer(void) = default;
    std::list<std::string> const &get_isa_regs(void) const override { return isa_regs_; }

    // from etiss_sc::CPUBase via CpuMultiplexerStructure
    std::forward_list<tlm::tlm_dmi> dmi_objects_{};
    void setupDMI(uint64_t addr) override;
    void setup(void) override;

    /************************************************************************
     * logging                                                              *
     ************************************************************************/
    // void console_log(tlm::tlm_generic_payload &gp, const char *name) const override;
    // void log_gp(tlm::tlm_generic_payload &gp) const override;
    void log_core_flags(fivp::CPUStructBase const *vrtl_core_struct) const override;

    void forward_clk() override; // TODO: ;
    void forward_rst() override; // TODO: ;

    MuxEvent_type do_switch_down(void) override;
    MuxEvent_type do_switch_down_checkpoint(fivp::uid_entry_t switch_uid) override;
    MuxEvent_type do_construct_cros(std::list<unsigned long> const &cro_ids) override;

#if defined(SYS_DIFF)
    std::vector<vrtlfi::td::UniqueElementTriplet> generate_system_diff(std::filesystem::path const &cro_dir) override;
#endif
    void advance_simulation(void) override;
    void advance_simulation_pos_edge(void) override;
    MuxEvent_type do_test_converge(void) override;
    MuxEvent_type prepare_finish_iss(void) override;

    bool get_direct_mem_ptr_instr(tlm::tlm_generic_payload &gp, tlm::tlm_dmi &dmi_data);
    bool get_direct_mem_ptr_data(tlm::tlm_generic_payload &gp, tlm::tlm_dmi &dmi_data);

    void b_transport_instr_faulty(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay);
    unsigned transport_dbg_instr_faulty(tlm::tlm_generic_payload &gp);
    void b_transport_data_faulty(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay);
    unsigned transport_dbg_data_faulty(tlm::tlm_generic_payload &gp);

    void b_transport_instr_reference(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay);
    unsigned transport_dbg_instr_reference(tlm::tlm_generic_payload &gp);
    void b_transport_data_reference(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay);
    unsigned transport_dbg_data_reference(tlm::tlm_generic_payload &gp);

    void b_transport_instr_iss(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay);
    unsigned transport_dbg_instr_iss(tlm::tlm_generic_payload &gp);
    void b_transport_data_iss(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay);
    unsigned transport_dbg_data_iss(tlm::tlm_generic_payload &gp);

    /************************************************************************
     * IP, GPR and CSR map                                                  *
     ************************************************************************/
    VRTLCoreStruct vrtl_core_;

    VRTLCoreStruct vrtl_ref_core_;
};
#endif /*__CVA6_VP_TransMuxer_H_*/
