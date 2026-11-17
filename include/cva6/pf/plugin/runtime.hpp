// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cva6/pf/plugin/runtime.hpp
/// @date 2020-05-21
/// @brief cva6 specific runtime management
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __CVA6_PF_PLUGIN_RUNTIME_HPP__
#define __CVA6_PF_PLUGIN_RUNTIME_HPP__

#include "plugin/runtime.hpp"

#include "pi/signalcapture.hpp"

class RuntimeManager final : public pf::plugin::RuntimeMonitor
{
  protected:
    vrtlfi::pi::Signal<uint32_t> commit0_idata_, commit1_idata_;
    vrtlfi::pi::Signal<uint64_t> commit0_pc_, commit1_pc_;
    vrtlfi::pi::Signal<uint8_t> commit0_ack_, commit1_ack_, commit0_exception_, commit1_exception_;

  public:
    Plugin::ret_t eval(uint64_t cycle, bool debug = false) override;

    RuntimeManager(const std::string &name, pf::ProxyFabric const *pf, const std::string &vrtl_core_name,
                   const pf::util::Config &loadcfg, std::filesystem::path output_path = "");
    virtual ~RuntimeManager(void) = default;
};

#endif /* __CVA6_PF_PLUGIN_RUNTIME_HPP__ */
