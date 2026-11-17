// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cva6_rtltrace.hpp
/// @date 2021-05-21
/// @brief cva6 specific micro-architecture observer (using DPI wrap)
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef ___CVA6_PF_PLUGIN_CVA6_RTLTRACE_HPP__
#define ___CVA6_PF_PLUGIN_CVA6_RTLTRACE_HPP__

#include "plugin/plugin.hpp"
#include "util/config.hpp"

#include "pi/signalcapture.hpp"
#include <systemc>

class RTLTrace : public pf::plugin::Plugin, public sc_core::sc_module
{
  public:
    SC_HAS_PROCESS(RTLTrace);

  protected:
    struct CcSegment
    {
        const uint64_t start_cc_{ 0 };
        const uint64_t end_cc_{ 0 };
        CcSegment(uint64_t start_cc, uint64_t end_cc)
            : start_cc_(start_cc <= end_cc ? start_cc : end_cc)
            , end_cc_(start_cc <= end_cc ? end_cc : start_cc)
        {
        }
        inline bool in_range(uint64_t cc) const { return ((cc >= start_cc_ && cc <= end_cc_) ? true : false); }
    };
    std::vector<std::unique_ptr<CcSegment>> tracesegs_{};

    struct find_fitting_ccseg
    {
        find_fitting_ccseg(uint64_t cc)
            : cc_(cc)
        {
        }
        bool operator()(const std::unique_ptr<CcSegment> &ccseg) { return ccseg->in_range(cc_); }

      private:
        uint64_t cc_;
    };

    class RTLTraceConfig final : public Plugin::PluginConfig
    {
      public:
        RTLTraceConfig(void);
    };

    vrtlfi::pi::Signal<uint8_t> priv_lvl;
    vrtlfi::pi::Signal<uint8_t> reset;
    vrtlfi::pi::Signal<uint64_t> frontend_PCGEN_npc;
    vrtlfi::pi::Signal<uint8_t> frontend_IF_instr_valid;
    vrtlfi::pi::Signal<uint8_t> frontend_IF_flush;
    vrtlfi::pi::Signal<uint64_t> frontend_IF_icache_vaddr;
    vrtlfi::pi::Signal<uint32_t> frontend_IF_icache_data;
    vrtlfi::pi::Signal<uint8_t> decode_ack;
    vrtlfi::pi::Signal<uint8_t> decode_flush;
    vrtlfi::pi::Signal<uint8_t> decode_fetch_entry_rdy;
    vrtlfi::pi::Signal<uint64_t> decode_instr_pc;
    vrtlfi::pi::Signal<uint32_t> decode_instr_ex_tval;
    vrtlfi::pi::Signal<uint8_t> decode_instr_iscompr;
    vrtlfi::pi::Signal<uint8_t> issue_scb_ack;
    vrtlfi::pi::Signal<uint8_t> issue_flush;
    vrtlfi::pi::Signal<uint64_t> issue_scb_instr_pc;
    vrtlfi::pi::Signal<uint32_t> issue_scb_instr_data;
    vrtlfi::pi::Signal<uint8_t> issue_scb_instr_iscompr;
    vrtlfi::pi::Signal<uint8_t> commit_port0_ack;
    vrtlfi::pi::Signal<uint8_t> commit_port0_except;
    vrtlfi::pi::Signal<uint64_t> commit_port0_pc;
    vrtlfi::pi::Signal<uint64_t> commit_port0_ex_tval;
    vrtlfi::pi::Signal<uint64_t> commit_port0_ex_cause;
    vrtlfi::pi::Signal<uint8_t> commit_port0_iscompr;
    vrtlfi::pi::Signal<uint8_t> commit_port1_ack;
    vrtlfi::pi::Signal<uint8_t> commit_port1_except;
    vrtlfi::pi::Signal<uint64_t> commit_port1_pc;
    vrtlfi::pi::Signal<uint64_t> commit_port1_ex_tval;
    vrtlfi::pi::Signal<uint64_t> commit_port1_ex_cause;
    vrtlfi::pi::Signal<uint8_t> commit_port1_iscompr;

  public:
    bool has_segments(void) const { return !tracesegs_.empty(); }

    template <typename sc_sense>
    void add_sensitivity(sc_sense &signal)
    {
        if (has_segments())
        {
            sensitive << sample_handle_;
            sensitive << signal;
        }
    }
    virtual void sample(void);
    Plugin::ret_t init(void);
    Plugin::ret_t eval(uint64_t cycle, bool debug = false);
    Plugin::ret_t final(uint64_t cycle);

    RTLTrace(const sc_core::sc_module_name name, pf::ProxyFabric const *pf, const std::string &vrtl_core_name,
             const pf::util::Config &loadcfg, std::filesystem::path output_path = "");
    virtual ~RTLTrace(void) = default;

  private:
    sc_core::sc_process_handle sample_handle_;
};

#include "util/h5_helper.hpp"
#include "util/epilogue.hpp"

class H5_RTLTrace final : public RTLTrace, public util::Epilogue
{
    struct raw_payload_data_t
    {
        uint64_t clock_cycle, pcgen, fetch_pc, decode_pc, issue_pc, commit0_pc, commit1_pc;
        uint64_t commit0_cause, commit1_cause;
        uint32_t fetch_data, decode_data, issue_data, commit0_data, commit1_data;
        uint32_t event_flags;
        uint8_t privilege;
    };
    fivp::util::H5_DatasetHelper<raw_payload_data_t> h5_handler_;

  public:
    void sample(void) override;
    int flush(void) override;
    H5_RTLTrace(const sc_core::sc_module_name name, pf::ProxyFabric const *pf, const std::string &vrtl_core_name,
                const pf::util::Config &loadcfg, std::filesystem::path output_path,
                std::filesystem::path h5_out_file_path, std::filesystem::path h5_group_path);
};

#endif /* ___CVA6_PF_PLUGIN_CVA6_RTLTRACE_HPP__ */
