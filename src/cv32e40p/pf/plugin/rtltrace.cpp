// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

#include "pf/plugin/rtltrace.hpp"

H5_RTLTrace::H5_RTLTrace(const sc_core::sc_module_name name, pf::ProxyFabric const *pf,
                         const std::string &vrtl_core_name, const pf::util::Config &loadcfg,
                         std::filesystem::path output_path, std::filesystem::path h5_out_file_path,
                         std::filesystem::path h5_group_path)
    : RTLTrace(name, pf, vrtl_core_name, loadcfg, output_path)
    , writer_(h5_out_file_path, h5_group_path)
{
}
