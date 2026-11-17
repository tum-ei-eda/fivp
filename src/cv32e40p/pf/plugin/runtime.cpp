// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cv32e40p/pf/plugin/runtime.cpp
/// @date 2021-05-27
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "pf/plugin/runtime.hpp"

pf::plugin::Plugin::ret_t RuntimeManager::eval(uint64_t cycle, bool debug)
{
    if (check_instruction(decode_idata.sample(), true) || check_pc(decode_pc.sample(), true) ||
        check_cycle_limit(cycle, true))
        return Plugin::RET::EXCEPT;
    return Plugin::RET::OK;
}

RuntimeManager::RuntimeManager(const std::string &name, pf::ProxyFabric const *pf, const std::string &vrtl_core_name,
                               const pf::util::Config &loadcfg, std::filesystem::path output_path)
    : RuntimeMonitor(name, pf, loadcfg, output_path)
    , decode_idata(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".id.idata"), 0xffffffffUL)
    , decode_pc(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".id.pc"), 0xffffffffUL)
{
}
