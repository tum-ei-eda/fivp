// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

#ifndef FIVP_CV32E40P_RTLTRACE_HPP
#define FIVP_CV32E40P_RTLTRACE_HPP

#include "plugin/cv32_rtltrace.hpp"
#include "util/epilogue.hpp"

using RTLTrace = pf::plugin::CV32RTLTrace;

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
