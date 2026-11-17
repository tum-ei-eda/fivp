// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// \file soc.cpp
/// \date 2023-03-30b
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "vp/soc.hpp"

#include "etiss-sc/tlm/base/soc.h"
#include "etiss-sc/tlm/generic/cpu.h"
#include "etiss-sc/utils/config.h"

#include "plugin/tlmtrace.hpp"

#include "fivpcore.hpp"
#include "vp/boot_rom.hpp"

namespace fivp
{
/*
SoC::SoC(std::string const &name, etiss_sc::SoCParams &&soc_params, fivp::CpuMuxParams&& cpu_mux_params,
         std::shared_ptr<fivp::FIVPCore> fivpcore)
    : etiss_sc::SoC(name.c_str(), std::move(soc_params)), fivpcore_(fivpcore)
    , cpu_mux_params_(std::move(cpu_mux_params))
{
}
*/
SoC::SoC(const sc_core::sc_module_name name, etiss_sc::SoCParams &&soc_params, fivp::CpuMuxParams &&cpu_mux_params,
         fivp::FIVPCore const &fivpcore)
    : etiss_sc::SoC(name, std::move(soc_params))
    , fivpcore_(fivpcore)
    , cpu_mux_params_(std::move(cpu_mux_params))
{
}

/*
void SoC::add_iss_cpu(etiss_sc::CPUParams &&cpu_params, tlm::tlm_target_socket<> *instr_target_socket,
                      tlm::tlm_target_socket<> *data_target_socket, sc_core::sc_signal<bool> &clk_i,
                      sc_core::sc_signal_inout_if<bool> &rst_i)
{
    auto cpu_name = cpu_params.name_;
    auto cpu = std::make_unique<etiss_sc::CPU>(cpu_name.c_str(), std::move(cpu_params));

    cpu->setup();

    for (size_t i = 0; i < cpu_mux_irq_srcs_.size(); i++)
        cpu->bindIRQ(i, iss_cpu_irq_srcs_[i]);

    // cpu->setupDMI();
    cpu->clk_i_(clk_i);
    cpu->rst_i_(rst_i);
    (*(cpu->instr_sock_i_))(*instr_target_socket);
    (*(cpu->data_sock_i_))(*data_target_socket);

    cpus_[cpu->name()] = std::move(cpu);
}
*/
void SoC::addBootROM(etiss_sc::MemParams &&params, std::string const &bus_name)
{
    const auto base = params.base_addr_;
    const auto size = params.size_;
    auto rom = std::make_unique<BootROM>("rom", std::move(params));
    rom->rst_i_(rst_i_);
    burnMem(rom.get()); // load ELF segments before exposing the read-only socket
    buses_.at(bus_name)->connectSlave(rom->sock_t_.get(), base, base + size);
    mems_["rom"] = std::move(rom);
}

int SoC::connect_cpu(std::unique_ptr<etiss_sc::CPUBase> cpu, std::string const &bus_name,
                     vrtlfi::plugin::TlmTrace<2> *tlmtrace)
{

    if (etiss_sc::SoC::cpus_.find(cpu->name()) == etiss_sc::SoC::cpus_.end())
    {
        // created cpu can be added to SoC cpu map, set it up next
        cpu->rst_i_(etiss_sc::SoC::rst_i_);
        cpu->clk_i_(clk_i_);

        etiss_sc::Bus *bus{ nullptr };
        try
        {
            bus = (buses_.at(bus_name)).get();
        }
        catch (const std::out_of_range &)
        {
            XREPORT_FATAL("Bus not found in fivp::SoC::add_cpu()");
        }
        if (tlmtrace != nullptr)
        {
            (*cpu->instr_sock_i_)(tlmtrace->get_target_socket(0));
            (*cpu->data_sock_i_)(tlmtrace->get_target_socket(1));
            bus->connectMaster(&(tlmtrace->get_initiator_socket()));
        }
        else
        {
            bus->connectMaster(cpu->instr_sock_i_.get());
            bus->connectMaster(cpu->data_sock_i_.get());
        }

        etiss_sc::SoC::cpus_[cpu->name()] = std::move(cpu);
    }
    else
    {
        XREPORT_FATAL("fivp::SoC::add_cpu: Named CPU already exists in etiss_sc::SoC::cpus_!");
        return 1;
    }
    return 0; // all good
}
} // namespace fivp
