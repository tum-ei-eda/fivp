// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file runtime.cpp
/// @date 2021-05-27
/// @modified 2023-11-20
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "pf/plugin/runtime.hpp"
#include "util/logging.hpp"

pf::plugin::Plugin::ret_t RuntimeManager::eval(uint64_t cycle, bool debug)
{
    if (check_instruction(decode_idata_.sample(), true) || check_pc(decode_pc_.sample(), true) ||
        check_cycle_limit(cycle, true))
        return Plugin::RET::EXCEPT;
    if (__UNLIKELY(static_cast<bool>(alert_major_.sample())))
    {
        fivp::util::logging::LOG_INFO("Major Security Alert From Core -> Detected Unrecoverable Fault!");
        raw_data_state_ = RuntimeExitManager_Exception_type::DETECTABLE_UNRECOVERABLE_FAULT;
        return Plugin::RET::EXCEPT;
    }
    if (__UNLIKELY(static_cast<bool>(alert_minor_.sample())))
    {
        fivp::util::logging::LOG_INFO("Minor Security Alert From Core -> Detected Unrecoverable Fault!");
        raw_data_state_ = RuntimeExitManager_Exception_type::DETECTABLE_UNRECOVERABLE_FAULT;
        return Plugin::RET::EXCEPT;
    }
    return Plugin::RET::OK;
}

RuntimeManager::RuntimeManager(const std::string &name, pf::ProxyFabric const *pf, const std::string &vrtl_core_name,
                               const pf::util::Config &loadcfg, std::filesystem::path output_path)
    : RuntimeMonitor(name, pf, loadcfg, output_path)
    , decode_idata_(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".id.idata"), 0xffffffffUL)
    , decode_pc_(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".id.pc"), 0xffffffffUL)
    , alert_major_(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".alert_major"), 0x1UL)
    , alert_minor_(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".alert_minor"), 0x1UL)
{
}
