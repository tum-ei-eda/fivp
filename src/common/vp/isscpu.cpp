// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

#include "vp/isscpu.hpp"
#include "util/logging.hpp"
#include "util/macros.hpp"

namespace fivp
{

ISSCPU::ISSCPU(sc_core::sc_module_name name, etiss_sc::CPUParams &&params, Boot_type const &boot_mode,
               DebugAccessPolicy policy)
    : etiss_sc::CPU(name, std::move(params))
    , boot_mode_(boot_mode)
    , debug_policy_(policy)
{
}

etiss_int32 ISSCPU::systemCallDbgRead(etiss_uint64 addr, etiss_uint8 *buffer, etiss_uint32 length)
{
    const auto result =
        static_cast<etiss_int32>(dbgTransaction(addr, buffer, length, tlm::TLM_READ_COMMAND, *instr_sock_i_));
    if (result < 0)
    {
        util::logging::LOG_DEBUG("ISSCPU: Instruction Bus Exception. ETISS_Returncode[", TO_HEXSTR_0x32(result), "]");
        return result;
    }
    if (result != length)
    {
        util::logging::LOG_DEBUG("ISSCPU: Instruction Bus Transaction Error.");
        return etiss::RETURNCODE::IBUS_READ_ERROR;
    }
    return etiss::RETURNCODE::NOERROR;
}

etiss_int32 ISSCPU::systemCallDRead(ETISS_CPU *cpu, etiss_uint64 addr, etiss_uint8 *buffer, etiss_uint32 length)
{
    const auto result = reset_terminate_handler_->execute();
    if (result != etiss::RETURNCODE::NOERROR)
        return result;
    transaction(cpu, addr, buffer, length, tlm::TLM_READ_COMMAND, *data_sock_i_);
    if (payload_.get_response_status() != tlm::TLM_OK_RESPONSE)
    {
        // Report the stalled read to FIVPCore. CPUFINISHED avoids the pinned
        // architecture's conflicting interpretation of the terminate code.
        terminate_callback_(CPUStatus::STUCK);
        return etiss::RETURNCODE::CPUFINISHED;
    }
    return etiss::RETURNCODE::NOERROR;
}

etiss_int32 ISSCPU::systemCallDWrite(ETISS_CPU *cpu, etiss_uint64 addr, etiss_uint8 *buffer, etiss_uint32 length)
{
    const auto result = reset_terminate_handler_->execute();
    if (result != etiss::RETURNCODE::NOERROR)
        return result;
    transaction(cpu, addr, buffer, length, tlm::TLM_WRITE_COMMAND, *data_sock_i_);
    // Both existing CV32 adapters ignore failed data writes.
    return etiss::RETURNCODE::NOERROR;
}

uint32_t ISSCPU::dbgTransaction(uint64_t addr, uint8_t *buffer, uint32_t length, tlm::tlm_command cmd,
                                tlm::tlm_initiator_socket<> &socket)
{
    if (debug_policy_.use_dmi)
    {
        for (auto d : dmi_objects_)
        {
            if (d.get_start_address() <= addr && addr <= d.get_end_address())
            {
                if (cmd == tlm::TLM_WRITE_COMMAND && d.is_write_allowed())
                {
                    dmiAccess(d.get_dmi_ptr() + addr - d.get_start_address(), buffer, length);
                    return length;
                }
                if (cmd == tlm::TLM_READ_COMMAND && d.is_read_allowed())
                {
                    dmiAccess(buffer, d.get_dmi_ptr() + addr - d.get_start_address(), length);
                    return length;
                }
                // Preserve S's direct bus fallback for a matching DMI range
                // without permission, including its unmodified response status.
                configurePayload(addr, cmd, buffer, length);
                return socket->transport_dbg(payload_);
            }
        }
    }
    configurePayload(addr, cmd, buffer, length);
    const auto result = socket->transport_dbg(payload_);
    if (payload_.get_response_status() != tlm::TLM_OK_RESPONSE)
    {
        payload_.set_response_status(tlm::TLM_OK_RESPONSE);
        if (cmd == tlm::TLM_WRITE_COMMAND)
            return length;
        if (debug_policy_.terminate_on_read_error)
        {
            std::cout << "I/F STUCK" << std::endl;
            reset_terminate_handler_->terminate();
        }
        terminate_callback_(CPUStatus::STUCK);
        return etiss::RETURNCODE::CPUFINISHED;
    }
    return result;
}

void ISSCPU::execute()
{
    // Direct RTL retains the ETISS object for injector registration but must
    // not let a second CPU execute against the same memory.
    if (boot_mode_ == +Boot_type::NONE)
    {
        status_ = CPUStatus::FINISHED;
        return;
    }
    // add_cpu() has already reset architectural state to the configured entry.
    // Acknowledge ETISS-SC's synthetic startup reset: the pinned RISC-V model
    // otherwise interprets the RESET return code as an illegal-instruction trap.
    reset_terminate_handler_->reset(false);
    reset_terminate_handler_->execute();
    etiss_sc::CPU::execute();
}

} // namespace fivp
