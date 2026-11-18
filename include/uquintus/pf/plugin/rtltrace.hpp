// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#ifndef FIVP_UQUINTUS_RTLTRACE_HPP
#define FIVP_UQUINTUS_RTLTRACE_HPP

#include "plugin/plugin.hpp"
#include "pi/signalcapture.hpp"
#include "util/h5_helper.hpp"
#include "util/epilogue.hpp"
#include <systemc>
#include <array>

class RTLTrace : public pf::plugin::Plugin, public sc_core::sc_module
{
  public:
    SC_HAS_PROCESS(RTLTrace);
    RTLTrace(sc_core::sc_module_name name, pf::ProxyFabric const *pf, const std::string &module,
             const pf::util::Config &config, std::filesystem::path output_path = "");
    bool has_segments() const { return !ranges_.empty() || !pc_ranges_.empty(); }
    template <typename Sensitivity>
    void add_sensitivity(Sensitivity &signal)
    {
        if (has_segments())
        {
            sensitive << sample_handle_;
            sensitive << signal;
        }
    }
    void sample();

  protected:
    struct Record
    {
        uint64_t clock_cycle;
        uint32_t pc[5], data[5];
        uint32_t trap_pc, trap_cause, trap_tval, event_flags;
        uint8_t privilege;
    };
    virtual void write_record(const Record &) {}

  private:
    class TraceConfig : public PluginConfig
    {
      public:
        TraceConfig()
        {
            set("trace_ranges", "");
            set("pc_ranges", "");
        }
    };
    struct Stage
    {
        vrtlfi::pi::Signal<uint32_t> pc, data;
        vrtlfi::pi::Signal<uint8_t> valid;
        explicit Stage(const std::string &name)
            : pc(vrtlfi::pi::SignalCapture::retrieve(name + ".pc"), 0xffffffffU)
            , data(vrtlfi::pi::SignalCapture::retrieve(name + ".idata"), 0xffffffffU)
            , valid(vrtlfi::pi::SignalCapture::retrieve(name + ".valid"), 1)
        {
        }
    };
    std::array<Stage, 5> stages_;
    vrtlfi::pi::Signal<uint8_t> reset_, privilege_, retire_, exception_, trap_;
    vrtlfi::pi::Signal<uint32_t> trap_pc_, trap_cause_, trap_tval_;
    std::vector<std::pair<uint64_t, uint64_t>> ranges_;
    std::vector<std::pair<uint32_t, uint32_t>> pc_ranges_;
    sc_core::sc_process_handle sample_handle_;
};

class H5_RTLTrace final : public RTLTrace, public util::Epilogue
{
    fivp::util::H5_DatasetHelper<Record> h5_handler_;
    void write_record(const Record &row) override { h5_handler_.write(row); }

  public:
    H5_RTLTrace(sc_core::sc_module_name name, pf::ProxyFabric const *pf, const std::string &module,
                const pf::util::Config &config, std::filesystem::path output_path,
                std::filesystem::path h5_out_file_path, std::filesystem::path h5_group_path);
    int flush() override { return h5_handler_.flush(); }
};

#endif
