// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

#ifndef FIVP_PLUGIN_CV32_RTLTRACE_HPP
#define FIVP_PLUGIN_CV32_RTLTRACE_HPP

#include "plugin/plugin.hpp"
#include "pi/signalcapture.hpp"
#include "util/h5_helper.hpp"
#include <systemc>

namespace pf::plugin
{

// The on-disk CV32 pipeline trace record is shared by P and S.
class CV32TraceWriter
{
  public:
    struct __attribute__((packed, aligned(4))) Record
    {
        uint64_t cc_;
        uint32_t prefetch_addr_;
        uint32_t prefetch_data_;
        uint32_t fetch_pc_;
        uint32_t fetch_data_;
        uint32_t decode_pc_;
        uint32_t decode_data_;
        uint32_t ecause_;
        uint32_t eventflags_;
    };
    static_assert(sizeof(Record) == 40, "Preserve the CV32 HDF5 record layout");

    CV32TraceWriter(std::filesystem::path h5_out_file_path, std::filesystem::path h5_group_path);
    void write(const Record &record) { h5_handler_.write(record); }
    int flush() { return h5_handler_.flush(); }

  private:
    fivp::util::H5_DatasetHelper<Record> h5_handler_;
};

class CV32RTLTrace : public pf::plugin::Plugin, public sc_core::sc_module
{
  public:
    SC_HAS_PROCESS(CV32RTLTrace);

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
        bool in_range(uint64_t cc) const { return cc >= start_cc_ && cc <= end_cc_; }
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

    class CV32RTLTraceConfig final : public Plugin::PluginConfig
    {
      public:
        CV32RTLTraceConfig(void);
    };

  protected:
    vrtlfi::pi::Signal<uint8_t> reset;
    vrtlfi::pi::Signal<uint8_t> fence;

    vrtlfi::pi::Signal<uint8_t> instr_req_o;
    vrtlfi::pi::Signal<uint32_t> instr_addr_o;
    vrtlfi::pi::Signal<uint8_t> instr_rvalid_i;
    vrtlfi::pi::Signal<uint32_t> instr_rdata_i;

    vrtlfi::pi::Signal<uint8_t> exc_irq;
    vrtlfi::pi::Signal<uint8_t> exc_pmp;
    vrtlfi::pi::Signal<uint8_t> exc_fetch;
    vrtlfi::pi::Signal<uint8_t> exc_ill_instr;
    vrtlfi::pi::Signal<uint8_t> exc_ebreak;
    vrtlfi::pi::Signal<uint8_t> exc_ecall;
    vrtlfi::pi::Signal<uint8_t> exc_cause;

    vrtlfi::pi::Signal<uint32_t> fetch_pc;
    vrtlfi::pi::Signal<uint32_t> fetch_idata;
    vrtlfi::pi::Signal<uint8_t> fetch_valid;

    vrtlfi::pi::Signal<uint32_t> decode_pc;
    vrtlfi::pi::Signal<uint32_t> decode_idata;
    vrtlfi::pi::Signal<uint8_t> decode_ready;

  public:
    bool has_segments(void) const { return !tracesegs_.empty(); }

    template <typename sc_sense>
    void add_sensitivity(sc_sense &sig)
    {
        if (has_segments())
        {
            this->sensitive << f_sample_handle_;
            this->sensitive_pos << f_sample_handle_;
            this->sensitive_neg << f_sample_handle_;
            this->sensitive << sig;
        }
    }

    virtual void sample(void);

  protected:
    virtual uint32_t sample_event_flags();
    void sample_h5(CV32TraceWriter &writer);

  public:
    CV32RTLTrace(const sc_core::sc_module_name name, pf::ProxyFabric const *pf, const std::string &vrtl_core_name,
                 const pf::util::Config &loadcfg, std::filesystem::path output_path = "");
    virtual ~CV32RTLTrace(void) = default;

  private:
    ::sc_core::sc_process_handle f_sample_handle_;
};

} // namespace pf::plugin

#endif
