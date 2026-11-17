// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cv32e40s/vp/transmuxer.h
/// @date 2023-11-20
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __CV32E40S_VP_TransMuxer_H_
#define __CV32E40S_VP_TransMuxer_H_

#include <systemc>
using namespace sc_core;
using namespace sc_dt;

// #include "multilevel/cpu_mux.hpp"
#include "multilevel/cpu_mux_structure.hpp"
#include "multilevel/cpu_mux_behavior.hpp"
#include "multilevel/switch_system.hpp"

#include <memory>
#include <queue>
#include <array>
#include "tlm_utils/simple_initiator_socket.h"
#include "tlm_utils/simple_target_socket.h"

#include "etiss-sc/tlm/generic/cpu.h"
// #include "jit/Arch/RISCV/RISCV.h"
#include "Vcv32e40s.h"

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

    // >> move to switch back base class?
    /************************************************************************
     * sc_events and status flags                                           *
     ************************************************************************/
    // memory interaction
    tlm::tlm_generic_payload last_rtl_instr_gp_{};
    uint8_t last_rtl_instr_gp_data_[4]{};
    uint8_t last_rtl_instr_gp_byteen_[4]{};
    sc_core::sc_event faultyRTL_instr_tlm_finished_{ "faultyRTL_instr_tlm_finished" };
    sc_core::sc_event referenceRTL_instr_tlm_finished_{ "referenceRTL_instr_tlm_finished_" };

    tlm::tlm_generic_payload last_rtl_data_gp_{};
    uint8_t last_rtl_data_gp_data_[4]{};
    uint8_t last_rtl_data_gp_byteen_[4]{};
    sc_core::sc_event faultyRTL_data_tlm_finished_{ "faultyRTL_data_tlm_finished" };
    sc_core::sc_event referenceRTL_data_tlm_finished_{ "referenceRTL_data_tlm_finished_" };
    std::list<std::string> isa_regs_{
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__register_file_wrapper_i__DOT__register_file_i__DOT__mem",
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__cs_registers_i__DOT__mstatus_csr_i__DOT__rdata_q",
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__cs_registers_i__DOT__mcause_csr_i__DOT__rdata_q",
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__cs_registers_i__DOT__mepc_csr_i__DOT__rdata_q",
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__cs_registers_i__DOT__mscratch_csr_i__DOT__rdata_q",
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__cs_registers_i__DOT__basic_mode_csrs__DOT__mtvec_csr_i__DOT__rdata_q",
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__cs_registers_i__DOT__basic_mode_csrs__DOT__mie_csr_i__DOT__rdata_q",
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__cs_registers_i__DOT__mhpmcounter_q"
    };
    std::list<std::string> const &get_isa_regs(void) const override { return isa_regs_; }
    std::vector<unsigned> get_CSRs(void) const
    {
        return std::vector<unsigned>{ 768, 769, 772, 773, 832, 833, 834, 835, 836 };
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
    std::list<uint64_t>
        nopified_iif_addrs_; ///< instruction interface addresses that where nopified during switch back pending!
    std::list<uint64_t>
        encountered_id_addrs_; ///< encountered (is_decoding == true) addresses since switch back pending!
  public:
    TransMuxer(sc_module_name const name, etiss_sc::CPUParams &&cpu_params, fivp::FIVPCore const &fivpcore);
    virtual ~TransMuxer(void) = default;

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

    MuxEvent_type do_switch_down(void) override { return MuxEvent_type::UNDEF; }
    MuxEvent_type do_switch_down_checkpoint(fivp::uid_entry_t switch_uid) override;
    MuxEvent_type do_construct_cros(std::list<unsigned long> const &cro_ids)
        override; ///< boot from CRO faulty (and reference) core. Write Memory state.

    void start_direct_rtl(void);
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
#endif /*__CV32E40S_VP_TransMuxer_H_*/
