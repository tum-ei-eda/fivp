// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

#include "pf/plugin/rtltrace.hpp"

uint32_t RTLTrace::sample_event_flags()
{
    // S records reset before the shared pipeline flags, then security alerts.
    uint32_t flags = static_cast<uint32_t>(reset.sample() & 1);
    flags |= CV32RTLTrace::sample_event_flags();
    flags |= static_cast<uint32_t>(alert_minor.sample() & 1) << 30;
    flags |= static_cast<uint32_t>(alert_major.sample() & 1) << 31;
    return flags;
}

RTLTrace::RTLTrace(const sc_core::sc_module_name name, pf::ProxyFabric const *pf, const std::string &vrtl_core_name,
                   const pf::util::Config &loadcfg, std::filesystem::path output_path)
    : CV32RTLTrace(name, pf, vrtl_core_name, loadcfg, output_path)
    , alert_minor(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".alert_minor"), 1)
    , alert_major(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".alert_major"), 1)
{
}

H5_RTLTrace::H5_RTLTrace(const sc_core::sc_module_name name, pf::ProxyFabric const *pf,
                         const std::string &vrtl_core_name, const pf::util::Config &loadcfg,
                         std::filesystem::path output_path, std::filesystem::path h5_out_file_path,
                         std::filesystem::path h5_group_path)
    : RTLTrace(name, pf, vrtl_core_name, loadcfg, output_path)
    , writer_(h5_out_file_path, h5_group_path)
{
}
