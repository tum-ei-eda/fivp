// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#ifndef FIVP_UQUINTUS_RUNTIME_HPP
#define FIVP_UQUINTUS_RUNTIME_HPP

#include "plugin/runtime.hpp"
#include "pi/signalcapture.hpp"

class RuntimeManager final : public pf::plugin::RuntimeMonitor
{
    vrtlfi::pi::Signal<uint32_t> pc_, instruction_;
    vrtlfi::pi::Signal<uint8_t> reset_, retire_, exception_;

  public:
    Plugin::ret_t eval(uint64_t cycle, bool debug = false) override;
    RuntimeManager(const std::string &name, pf::ProxyFabric const *pf, const std::string &module,
                   const pf::util::Config &config, std::filesystem::path output_path = "");
};

#endif
