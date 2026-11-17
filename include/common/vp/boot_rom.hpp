/*
 * Copyright 2026 Chair of EDA, Technical University of Munich
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FIVP_COMMON_BOOT_ROM_HPP
#define FIVP_COMMON_BOOT_ROM_HPP

#include "etiss-sc/tlm/generic/mem.h"

namespace fivp
{
// The dependency's Mem::is_rom_ flag does not enforce write protection.
// Reject bus/debug writes so the immutable ROM need not enter RAM checkpoints.
class BootROM final : public etiss_sc::Mem
{
  public:
    BootROM(sc_core::sc_module_name name, etiss_sc::MemParams &&params)
        : etiss_sc::Mem(name, std::move(params))
    {
    }

    void b_transport(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay) override
    {
        if (gp.is_write())
        {
            gp.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE);
            gp.set_dmi_allowed(false);
            return;
        }
        etiss_sc::Mem::b_transport(gp, delay);
    }
    unsigned int transport_dbg(tlm::tlm_generic_payload &gp) override
    {
        if (gp.is_write())
        {
            gp.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE);
            return 0;
        }
        return etiss_sc::Mem::transport_dbg(gp);
    }
    bool get_direct_mem_ptr(tlm::tlm_generic_payload &gp, tlm::tlm_dmi &dmi) override
    {
        if (gp.is_write())
            return false;
        const bool granted = etiss_sc::Mem::get_direct_mem_ptr(gp, dmi);
        dmi.allow_read();
        return granted;
    }
};
} // namespace fivp
#endif
