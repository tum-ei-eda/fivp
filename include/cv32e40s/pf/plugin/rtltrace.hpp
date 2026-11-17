// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

#ifndef FIVP_CV32E40S_RTLTRACE_HPP
#define FIVP_CV32E40S_RTLTRACE_HPP

#include "plugin/cv32_rtltrace.hpp"
#include "util/epilogue.hpp"

class RTLTrace : public pf::plugin::CV32RTLTrace
{
  protected:
    uint32_t sample_event_flags() override;

  public:
    RTLTrace(const sc_core::sc_module_name name, pf::ProxyFabric const *pf, const std::string &vrtl_core_name,
             const pf::util::Config &loadcfg, std::filesystem::path output_path = "");

  private:
    vrtlfi::pi::Signal<uint8_t> alert_minor;
    vrtlfi::pi::Signal<uint8_t> alert_major;
};

class H5_RTLTrace final : public RTLTrace, public util::Epilogue
{
    pf::plugin::CV32TraceWriter writer_;

  public:
    void sample() override { sample_h5(writer_); }
    int flush() override { return writer_.flush(); }

    H5_RTLTrace(const sc_core::sc_module_name name, pf::ProxyFabric const *pf, const std::string &vrtl_core_name,
                const pf::util::Config &loadcfg, std::filesystem::path output_path,
                std::filesystem::path h5_out_file_path, std::filesystem::path h5_group_path);
};

#endif
