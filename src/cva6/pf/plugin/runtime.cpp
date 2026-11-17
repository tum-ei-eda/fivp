// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cva6/pf/plugin/runtime.cpp
/// @date 2021-05-27
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "pf/plugin/runtime.hpp"

pf::plugin::Plugin::ret_t RuntimeManager::eval(uint64_t cycle, bool debug)
{
    // Check only valid retire boundaries, including exceptions without ack.
    // Preserve slot priority and short-circuit sampling of slot 1.
    auto check = [&](bool valid, uint64_t pc, uint32_t data)
    { return valid && (check_instruction(data) || check_pc(pc)); };
    if (check(commit0_ack_.sample() || commit0_exception_.sample(), commit0_pc_.sample(), commit0_idata_.sample()) ||
        check(commit1_ack_.sample() || commit1_exception_.sample(), commit1_pc_.sample(), commit1_idata_.sample()) ||
        check_cycle_limit(cycle))
        return Plugin::RET::EXCEPT;
    return Plugin::RET::OK;
}

RuntimeManager::RuntimeManager(const std::string &name, pf::ProxyFabric const *pf, const std::string &vrtl_core_name,
                               const pf::util::Config &loadcfg, std::filesystem::path output_path)
    : RuntimeMonitor(name, pf, loadcfg, output_path)
    , commit0_idata_(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[0].ex.tval"), 0xffffffffULL)
    , commit1_idata_(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[1].ex.tval"), 0xffffffffULL)
    , commit0_pc_(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[0].pc"), 0xffffffffffffffffULL)
    , commit1_pc_(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[1].pc"), 0xffffffffffffffffULL)
    , commit0_ack_(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[0].ack"), 1)
    , commit1_ack_(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[1].ack"), 1)
    , commit0_exception_(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[0].except"), 1)
    , commit1_exception_(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[1].except"), 1)
{
}
