// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cv32e40s/pf/plugin/runtime.hpp
/// @date 2020-05-21
/// @date 2023-11-20
/// @brief cv32e40s specific runtime management
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __CV32E40S_PF_PLUGIN_RUNTIME_HPP__
#define __CV32E40S_PF_PLUGIN_RUNTIME_HPP__

#include "plugin/runtime.hpp"

#include "pi/signalcapture.hpp"

class RuntimeManager final : public pf::plugin::RuntimeMonitor
{
  protected:
    vrtlfi::pi::Signal<uint32_t> decode_idata_;
    vrtlfi::pi::Signal<uint32_t> decode_pc_;
    vrtlfi::pi::Signal<uint8_t> alert_major_;
    vrtlfi::pi::Signal<uint8_t> alert_minor_;

  public:
    Plugin::ret_t eval(uint64_t cycle, bool debug = false) override;

    RuntimeManager(const std::string &name, pf::ProxyFabric const *pf, const std::string &vrtl_core_name,
                   const pf::util::Config &loadcfg, std::filesystem::path output_path = "");
    virtual ~RuntimeManager(void) = default;
};

#endif /* __CV32E40S_PF_PLUGIN_RUNTIME_HPP__ */
