// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cv32e40p/vp/transmuxer.h
/// @date 2022-06-06
/// @author lasse.urban@tum.de
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __CV32E40P_VP_TRANSMUXER_H__
#define __CV32E40P_VP_TRANSMUXER_H__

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
#include "Vcv32e40p_top.h"

#include "util/types.hpp"

#include "etiss-sc/utils/xreport.hpp"

#include "rtlcpu.h"
#include "rmap.h"

namespace fivp
{
class FIVPCore;
}

#define N_IRQ_LINES 12
#define BOOT_ADDR_WIDTH 32

class TransMuxer : public fivp::CpuMultiplexerBehavior,
                   public fivp::CpuMultiplexerStructure</*TLM_PARENT_T:*/ TransMuxer,
                                                        /*N_CPU:*/ 3,
                                                        /*N_IRQ:*/ N_IRQ_LINES>
{
    SC_HAS_PROCESS(TransMuxer);

    typedef fivp::CpuMultiplexerStructure</*TLM_PARENT_T:*/ TransMuxer, /*N_CPU:*/ 3,
                                          /*N_IRQ:*/ N_IRQ_LINES>
        mux_struct_t;
    typedef fivp::mux_rtlcpu_ports_t</*N_IRQ:*/ N_IRQ_LINES, /*BOOT_ADDR_WIDTH:*/ BOOT_ADDR_WIDTH> rtl_signals_t;
    typedef fivp::mux_cpu_ports_t</*N_IRQ:*/ N_IRQ_LINES> iss_signals_t;

    typedef RTLCPU rtl_cpu_t;

    // >> move to switch back base class?
    /************************************************************************
     * Buffer for mem read and write                                        *
     ************************************************************************/
    enum class BufferStatus
    {
        free,
        blocked_write,
        blocked_read
    };
    BufferStatus blocking_data_status_ = BufferStatus::free;
    /************************************************************************
     * sc_events and status flags                                           *
     ************************************************************************/
    // memory interaction
    sc_core::sc_event resume_iss_cpu_after_mem_read_write_{ "resume_iss_cpu_after_mem_read_write_event" };

    bool iss_cpu_paused_on_mem_read_write_{ false };
    bool vrtl_mem_interaction_disabled_{ false };

    // interrupt handling
    sc_core::sc_event iss_cpu_and_vrtl_cpu_aligned_{ "iss_cpu_and_vrtl_cpu_aligned_event" };
    bool iss_cpu_paused_on_interrupt_{ false };
    bool pending_interrupt_{ false };

    SimulationMode sim_mode_{ SimulationMode::switch_without_ref };
    // switching and switch mode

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

    std::list<std::string> const isa_regs_{
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__id_stage_i__DOT__register_file_i__DOT__mem",
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__cs_registers_i__DOT__mstatus_q",
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__cs_registers_i__DOT__mcause_q",
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__cs_registers_i__DOT__mepc_q",
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__cs_registers_i__DOT__mscratch_q",
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__cs_registers_i__DOT__mtvec_q",
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__cs_registers_i__DOT__mie_q",
        std::string("TOP.") + std::string(PP_TO_STR(FIVP_RTL_TOP_NAME)) +
            "__DOT__wrapper_i__DOT__core_i__DOT__cs_registers_i__DOT__mhpmcounter_q"
    };
    virtual std::list<std::string> const &get_isa_regs(void) const { return isa_regs_; }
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

    bool iss_cpu_and_vrtl_cpu_aligned(fivp::CPUStructBase const *vrtl_core_struct) const;
    /************************************************************************
     * logging                                                              *
     ************************************************************************/
    // void console_log(tlm::tlm_generic_payload &gp, const char *name) const override;
    // void log_gp(tlm::tlm_generic_payload &gp) const override;
    void log_core_flags(fivp::CPUStructBase const *vrtl_core_struct) const override;

    void forward_clk() override; // ~TODO~: ;
    void forward_rst() override; // ~TODO~: seems fine;
    void handle_interrupt();     // ~TODO~: not used anymore?;

    MuxEvent_type do_switch_down(void) override;
    MuxEvent_type do_switch_down_checkpoint(
        fivp::uid_entry_t switch_uid) override; ///< boot from CRO faulty (and reference) core. Write Memory state.
    MuxEvent_type do_construct_cros(std::list<unsigned long> const &cro_ids) override;

#ifdef DO_COMPARE_V2
    void start_direct_rtl(void);
    void advance_simulation(void) override;
    void advance_simulation_pos_edge(void) override;
#else
#endif
    MuxEvent_type do_test_converge(void) override;
    MuxEvent_type do_checkpoint_restore_object_maskcheck_converge(void) override;
    int do_restore_refcore_from_checkpoint(std::filesystem::path const &cro_dir) override;
    int memcmp_sim_vs_checkpoint(std::filesystem::path const &cro_dir) const override;
    std::vector<vrtlfi::td::UniqueElementTriplet> generate_system_hashes(void) const override;
    // std::vector<vrtlfi::td::UniqueElementTriplet> generate_system_hash_diff_mro(std::filesystem::path const& cro_dir,
    //     uint64_t current_clock_cycle) const override;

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

#if defined(SYS_DIFF)
    std::vector<vrtlfi::td::UniqueElementTriplet> generate_system_diff(std::filesystem::path const &cro_dir);
#endif

    /************************************************************************
     * IP, GPR and CSR map                                                  *
     ************************************************************************/
    VRTLCoreStruct vrtl_core_;

    VRTLCoreStruct vrtl_ref_core_;
};
#endif /*__CV32E40P_VP_TRANSMUXER_H__*/
