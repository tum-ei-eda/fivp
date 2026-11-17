// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

#ifndef FIVP_VP_ISSCPU_HPP
#define FIVP_VP_ISSCPU_HPP

#include "etiss-sc/tlm/generic/cpu.h"
#include "util/types.hpp"

namespace fivp
{

// Shared ETISS adapter; each core retains its existing debug-bus policy.
class ISSCPU : public etiss_sc::CPU
{
  public:
    struct DebugAccessPolicy
    {
        bool use_dmi;
        bool terminate_on_read_error;
    };

    // The frontend owns boot_mode for the lifetime of the CPU.
    ISSCPU(sc_core::sc_module_name name, etiss_sc::CPUParams &&params, Boot_type const &boot_mode,
           DebugAccessPolicy policy);

  protected:
    void execute() override;
    etiss_int32 systemCallDbgRead(etiss_uint64 addr, etiss_uint8 *buffer, etiss_uint32 length) override;
    etiss_int32 systemCallDRead(ETISS_CPU *cpu, etiss_uint64 addr, etiss_uint8 *buffer, etiss_uint32 length) override;
    etiss_int32 systemCallDWrite(ETISS_CPU *cpu, etiss_uint64 addr, etiss_uint8 *buffer, etiss_uint32 length) override;
    uint32_t dbgTransaction(uint64_t addr, uint8_t *buffer, uint32_t length, tlm::tlm_command cmd,
                            tlm::tlm_initiator_socket<> &socket) override;

  private:
    Boot_type const &boot_mode_;
    const DebugAccessPolicy debug_policy_;
};

} // namespace fivp

#endif
