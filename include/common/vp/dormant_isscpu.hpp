// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#pragma once

#include "etiss-sc/tlm/generic/cpu.h"
#include <utility>

namespace fivp
{
class FIVPCore;

// Direct-RTL cores retain the common injector registration interface without
// executing an ISS against shared memory or claiming architectural migration.
class DormantISSCPU final : public etiss_sc::CPU
{
  public:
    DormantISSCPU(sc_core::sc_module_name name, etiss_sc::CPUParams &&params, const FIVPCore &)
        : etiss_sc::CPU(name, std::move(params))
    {
    }

  protected:
    void execute() override { status_ = CPUStatus::FINISHED; }
};
} // namespace fivp
