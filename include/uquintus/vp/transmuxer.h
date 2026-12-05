// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#ifndef FIVP_UQUINTUS_TRANSMUXER_H
#define FIVP_UQUINTUS_TRANSMUXER_H

#include "multilevel/cpu_mux_structure.hpp"
#include "multilevel/cpu_mux_behavior.hpp"
#include "multilevel/switch_system.hpp"
#include "vp/rtlcpu.h"
#include "vp/rmap.h"
#include <array>
#include <deque>

class TransMuxer : public fivp::CpuMultiplexerBehavior, public fivp::CpuMultiplexerStructure<TransMuxer, 3, N_IRQ_LINES>
{
    SC_HAS_PROCESS(TransMuxer);
    using mux_struct_t = fivp::CpuMultiplexerStructure<TransMuxer, 3, N_IRQ_LINES>;
    using rtl_signals_t = fivp::mux_rtlcpu_ports_t<N_IRQ_LINES, N_BOOT_ADDR_BITS>;
    using iss_signals_t = fivp::mux_cpu_ports_t<N_IRQ_LINES>;

    // Replay completed responses instead of repeating peripheral side effects.
    // Instruction/data and read/write streams have independent ordering.
    struct Response
    {
        uint64_t address;
        tlm::tlm_command command;
        unsigned streaming_width;
        std::vector<uint8_t> data, byte_enable;
        tlm::tlm_response_status status;
        sc_core::sc_time ready;
    };
    std::array<std::deque<Response>, 4> reference_responses_;
    sc_core::sc_event response_available_;
    sc_core::sc_event clock_mode_changed_;
    const std::list<std::string> isa_regs_{};
    void start_direct_rtl();
    void start_checkpoint_rtl();
    void run_checkpoint_segment();
    std::shared_ptr<fivp::SwitchSystemAddressCallback> switch_system_;
    bool peripheral_access_seen_ = false;
    void save_checkpoint(const std::filesystem::path &path);
    bool restore_checkpoint(const std::filesystem::path &path, bool reference_only,
                            const uint64_t *terminal_reference_cycle = nullptr);
    std::vector<uint64_t> current_interface_state() const;
    std::vector<uint64_t> checkpoint_interface_state(const std::filesystem::path &path) const;

    void transport_faulty(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay, unsigned channel);
    void replay_reference(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay, unsigned channel);
    std::vector<unsigned> get_CSRs() const override
    {
        std::vector<unsigned> ids;
        for (const auto &entry : vrtl_core_.CSR)
            ids.push_back(entry.first);
        return ids;
    }
    RTLCPU &get_faultyRTL_cpu() { return *dynamic_cast<RTLCPU *>(cpus_.at(FAULTY_RTL_CPU_NAME).get()); }
    RTLCPU &get_referenceRTL_cpu() { return *dynamic_cast<RTLCPU *>(cpus_.at(REFERENCE_RTL_CPU_NAME).get()); }
    rtl_signals_t &get_faulty_signals()
    {
        return *dynamic_cast<rtl_signals_t *>(cpus_ports_.at(FAULTY_RTL_CPU_NAME).get());
    }
    rtl_signals_t &get_reference_signals()
    {
        return *dynamic_cast<rtl_signals_t *>(cpus_ports_.at(REFERENCE_RTL_CPU_NAME).get());
    }
    iss_signals_t &get_iss_signals() { return *dynamic_cast<iss_signals_t *>(cpus_ports_.at(ISS_CPU_NAME).get()); }
    std::vector<std::pair<std::string, uint64_t>> get_cpus_program_counters() const override;

  public:
    TransMuxer(sc_module_name name, etiss_sc::CPUParams &&params, fivp::FIVPCore const &core);
    const std::list<std::string> &get_isa_regs() const override { return isa_regs_; }
    void register_switch_system(std::shared_ptr<fivp::SwitchSystemAddressCallback> callback) override
    {
        switch_system_ = std::move(callback);
    }
    void setupDMI(uint64_t addr) override;
    void setup() override;
    bool capture_terminal_state() override;
    void log_core_flags(fivp::CPUStructBase const *core) const override;
    void forward_clk() override;
    void forward_rst() override;
    MuxEvent_type do_switch_down() override;
    MuxEvent_type do_switch_down_checkpoint(fivp::uid_entry_t uid) override;
    MuxEvent_type do_construct_cros(const std::list<unsigned long> &ids) override;
#if defined(SYS_DIFF)
    std::vector<vrtlfi::td::UniqueElementTriplet> generate_system_diff(const std::filesystem::path &path) override;
#endif
    void advance_simulation() override;
    void advance_simulation_pos_edge() override;
    MuxEvent_type do_test_converge() override;
    MuxEvent_type do_checkpoint_restore_object_maskcheck_converge() override;
    int do_restore_refcore_from_checkpoint(const std::filesystem::path &path) override;
    int memcmp_sim_vs_checkpoint(const std::filesystem::path &path) const override;
    std::vector<vrtlfi::td::UniqueElementTriplet> generate_system_hashes() const override;
    void register_checkpoint_hash(uint64_t cycle);
    void prepare_finish_rtl() override;
    MuxEvent_type prepare_finish_iss() override;
    bool get_direct_mem_ptr_instr(tlm::tlm_generic_payload &gp, tlm::tlm_dmi &dmi);
    bool get_direct_mem_ptr_data(tlm::tlm_generic_payload &gp, tlm::tlm_dmi &dmi);
    void b_transport_instr_faulty(tlm::tlm_generic_payload &gp, sc_time &delay);
    void b_transport_data_faulty(tlm::tlm_generic_payload &gp, sc_time &delay);
    void b_transport_instr_reference(tlm::tlm_generic_payload &gp, sc_time &delay);
    void b_transport_data_reference(tlm::tlm_generic_payload &gp, sc_time &delay);
    void b_transport_instr_iss(tlm::tlm_generic_payload &gp, sc_time &delay);
    void b_transport_data_iss(tlm::tlm_generic_payload &gp, sc_time &delay);
    unsigned transport_dbg_instr_faulty(tlm::tlm_generic_payload &gp);
    unsigned transport_dbg_data_faulty(tlm::tlm_generic_payload &gp);
    unsigned transport_dbg_instr_reference(tlm::tlm_generic_payload &gp);
    unsigned transport_dbg_data_reference(tlm::tlm_generic_payload &gp);
    unsigned transport_dbg_instr_iss(tlm::tlm_generic_payload &gp);
    unsigned transport_dbg_data_iss(tlm::tlm_generic_payload &gp);
    VRTLCoreStruct vrtl_core_, vrtl_ref_core_;
};

#endif
