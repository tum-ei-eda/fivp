// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file soc_impl.hpp
/// @date 2023-11-21
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_VP_SOC_IMPL_HPP__
#define __COMMON_VP_SOC_IMPL_HPP__

#include "soc.hpp"

#include "etiss-sc/tlm/generic/mem.h"
#include "timer.h"
#include "uart.h"
#include "spi_master.h"
#include "gpio.h"
#include "clint.h"
#include "plic.h"

#include "util/macros.hpp"

#include "fivpcore.hpp"

template <typename transmuxer_t, typename rtl_trace_t, size_t N_TRANSMUXER_TLM_SOCKETS>
FISoC<transmuxer_t, rtl_trace_t, N_TRANSMUXER_TLM_SOCKETS>::FISoC(const sc_module_name name,
                                                                  FISoCParams &&fi_soc_params,
                                                                  etiss_sc::SoCParams &&soc_params,
                                                                  fivp::CpuMuxParams &&cpu_mux_params,
                                                                  fivp::FIVPCore const &fivpcore)
    : fivp::SoC(name, std::move(soc_params), std::move(cpu_mux_params), fivpcore)
    , fi_soc_params_{ std::move(fi_soc_params) }
{
    auto const &simmode = fivpcore_.frontend().get_simulation_mode();
    auto const &convmode = fivpcore_.frontend().get_converge_mode();
    auto const &bootmode = fivpcore_.frontend().get_boot_mode();

    if (simmode == +SimulationLevel_type::RTL)
    {
        // createFaultyRTL<VRTLMODAPI>("vrtl_core_1");
        //  CpuMultiplexerBase::faulty_api_ = std::make_shared<VRTLMODAPI>("vrtl_core_1");
        std::string name_ = cpu_mux_params_.name_;

        if (bootmode == +Boot_type::FAST_FORWARD_ISS || bootmode == +Boot_type::CHECKPOINT ||
            bootmode == +Boot_type::NONE || convmode == +Converge_type::TEST_SWITCHUP)
        {
            auto cpu_mux = fivpcore_.createCpuMux<transmuxer_t>(name_.c_str(), std::move(cpu_mux_params_));
            cpu_mux->setup();
            addCPU(name_, std::move(cpu_mux));
        }
    }
    else if (simmode == +SimulationLevel_type::ISS)
    {
        // TODO: basic single ISS cpu type
    }
}

template <typename transmuxer_t, typename rtl_trace_t, size_t N_TRANSMUXER_TLM_SOCKETS>
void FISoC<transmuxer_t, rtl_trace_t, N_TRANSMUXER_TLM_SOCKETS>::setup(
    vrtlfi::plugin::TlmTrace<N_TRANSMUXER_TLM_SOCKETS> *tlmtrace, rtl_trace_t *rtltrace_faulty,
    rtl_trace_t *rtltrace_ref)
{
    // create bus and all bus slaves
    FISoC<transmuxer_t, rtl_trace_t, N_TRANSMUXER_TLM_SOCKETS>::setup();
    etiss_sc::Bus *bus{ nullptr };
    try
    {
        bus = (buses_.at(N_CPU_BUS)).get();
    }
    catch (const std::out_of_range &)
    {
        XREPORT_FATAL("bus not found in FISoC::setup()");
    }
    // cpu Multiplexer
    if (cpus_.size() == 0)
    {
        XREPORT_FATAL("Not a single CPU in SoC::cpus_. FISoC::setup()");
    }
    if (cpus_.size() > 1)
    {
        XREPORT_WARNING("more than one CPU in SoC::cpus_. Intentional? FISoC::setup()");
    }
    for (auto &[cpu_name, cpu_ptr] : cpus_)
    {
        cpu_ptr->clk_i_(clk_i_);
        cpu_ptr->rst_i_(rst_i_);

        size_t id = 0;
        for (auto &interrupt_line : cpu_irq_srcs_)
        {
            cpu_ptr->bindIRQ(id++, interrupt_line);
        }

        if (tlmtrace != nullptr)
        {
            (*cpu_ptr->instr_sock_i_)(tlmtrace->get_target_socket(0));
            (*cpu_ptr->data_sock_i_)(tlmtrace->get_target_socket(1));
            bus->connectMaster(&(tlmtrace->get_initiator_socket()));
        }
        else
        {
            bus->connectMaster(cpu_ptr->instr_sock_i_.get());
            bus->connectMaster(cpu_ptr->data_sock_i_.get());
        }

        // possibly cpu_ptr is a multiplexer which will decide how to handle dmi access, i.e., restrict it during
        // switching etc. However, we normally want to enable DMI for non-peripheral memory.
        // DMI stays disabled here; the multiplexer controls switching and trace policy.
    }

    if (rtltrace_faulty != nullptr)
    {
        rtltrace_faulty->add_sensitivity(clk_i_.negedge_event());
        // rtltrace_faulty->add_sensitivity(clk_i_.posedge_event());
    }

    if (rtltrace_ref != nullptr)
    {
        rtltrace_ref->add_sensitivity(clk_i_.negedge_event());
    }
}

template <typename transmuxer_t, typename rtl_trace_t, size_t N_TRANSMUXER_TLM_SOCKETS>
void FISoC<transmuxer_t, rtl_trace_t, N_TRANSMUXER_TLM_SOCKETS>::setup(void)
{
    readElfFiles();

    fivp::SoC::addBus<etiss_sc::Bus>(N_CPU_BUS, std::move(soc_params_.bus_params_));
    auto bus = buses_.at(N_CPU_BUS).get();

    if (fi_soc_params_.rom_enabled_)
        addBootROM(std::move(fi_soc_params_.rom_params_), N_CPU_BUS);
    addMem("dram", std::move(fi_soc_params_.dram_params_), N_CPU_BUS);
    auto dram = mems_.at("dram").get();
    if (dram == nullptr)
        XREPORT_FATAL("dram not found in FISoC::setup()"); // critical check

    addPer<vpvper::pulpino::UART<etiss_sc::SoC>>("uart_if", std::move(fi_soc_params_.uart_params_), N_CPU_BUS);
    auto uart = pers_.at("uart_if").get();
    if (uart == nullptr)
        XREPORT_FATAL("uart not found in FISoC::setup()"); // critical check
    // bind uart interrupt
    (uart)->bindIRQ(0, &irq_srcs_n_[1]);

    addPer<vpvper::pulpino::Timer<etiss_sc::SoC>>("timer", std::move(fi_soc_params_.timer_params_), N_CPU_BUS);
    auto timer = pers_.at("timer").get();
    if (timer == nullptr)
        XREPORT_FATAL("timer not found in FISoC::setup()"); // critical check
    // bind timer interrupts
    for (size_t i = 0; i < 4; ++i)
        timer->bindIRQ(i, &irq_srcs_n_[2 + i]);

    addPer<vpvper::pulpino::Clint<etiss_sc::SoC>>("clint", std::move(fi_soc_params_.clint_params_), N_CPU_BUS);
    auto clint = pers_.at("clint").get();
    if (clint == nullptr)
        XREPORT_FATAL("clint not found in FISoC::setup()"); // critical check
    // bind clint interrupts
    clint->bindIRQ(0, &core_irq_ipi_n_);
    clint->bindIRQ(1, &core_irq_time_n_);

    addPer<vpvper::pulpino::Plic<etiss_sc::SoC, 1, 6, 0xffffffff>>("plic", std::move(fi_soc_params_.plic_params_),
                                                                   N_CPU_BUS);
    auto plic = dynamic_cast<vpvper::pulpino::Plic<etiss_sc::SoC, 1, 6, 0xffffffff> *>(pers_.at("plic").get());
    if (plic == nullptr)
        XREPORT_FATAL("plic not found in FISoC::setup()"); // critical check
    // bind plic interrupts
    plic->bindIRQ(0, &core_irq_mext_n_);
    for (size_t i = 0; i < plic->irq_srcs_i_.size(); ++i)
        plic->irq_srcs_i_[i].bind(irq_srcs_n_[i]);
}

// helper

template <typename transmuxer_t, typename rtl_trace_t, size_t N_TRANSMUXER_TLM_SOCKETS>
void FISoC<transmuxer_t, rtl_trace_t, N_TRANSMUXER_TLM_SOCKETS>::readElfFiles()
{
    std::string range = etiss::cfg().get<std::string>("vp.elf_file", "");
    XREPORT_INFO(pf::util::concatenate("configured ELFs to load: ", range));

    if (range != "")
    {
        std::vector<std::string> elf_file_paths;
        size_t pos = 0;
        std::string delimiter = ",";
        std::string elf_file_path;

        do
        {
            pos = range.find(delimiter);
            elf_file_path = range.substr(0, pos);
            range.erase(0, pos + delimiter.length());
            if (elf_file_path != "")
            {
                try
                {
                    auto elf_reader = std::make_unique<ELFIO::elfio>();
                    if (!elf_reader->load(elf_file_path))
                        XREPORT_FATAL(pf::util::concatenate("Could not load ELF file: ", elf_file_path));
                    for (const auto &segment : elf_reader->segments)
                    {
                        const auto file_size = segment->get_file_size();
                        const auto memory_size = segment->get_memory_size();
                        const auto address = segment->get_physical_address();
                        const auto fits_memory = [address](const etiss_sc::MemParams &memory, uint64_t length)
                        {
                            // Subtract only after checking the lower bound; never add segment sizes to addresses.
                            return address >= memory.base_addr_ && address - memory.base_addr_ < memory.size_ &&
                                   length <= memory.size_ - (address - memory.base_addr_);
                        };
                        if (segment->get_type() == ELFIO::PT_LOAD)
                        {
                            if (file_size > memory_size)
                                XREPORT_FATAL("ELF PT_LOAD segment " << segment->get_index() << " in " << elf_file_path
                                                                     << " has file size greater than memory size");
                            // Empty segments do not consume memory, even when their address is unmapped.
                            if (memory_size != 0 && !fits_memory(fi_soc_params_.dram_params_, memory_size) &&
                                !(fi_soc_params_.rom_enabled_ && fits_memory(fi_soc_params_.rom_params_, memory_size)))
                                XREPORT_FATAL("ELF PT_LOAD segment "
                                              << segment->get_index() << " in " << elf_file_path
                                              << " is outside configured RAM/ROM (physical address " << address
                                              << ", memory size " << memory_size << ")");
                        }
                        // ETISS-SC copies every segment whose start is mapped, including non-PT_LOAD metadata.
                        // Check each destination separately, since configured RAM and ROM can overlap.
                        const auto valid_file_copy = [&](const etiss_sc::MemParams &memory)
                        { return !fits_memory(memory, 0) || fits_memory(memory, file_size); };
                        if (!valid_file_copy(fi_soc_params_.dram_params_) ||
                            (fi_soc_params_.rom_enabled_ && !valid_file_copy(fi_soc_params_.rom_params_)))
                            XREPORT_FATAL("ELF segment " << segment->get_index() << " in " << elf_file_path
                                                         << " has file data beyond configured RAM/ROM");
                    }
                    elf_readers_.push_back(std::move(elf_reader));
                    XREPORT_INFO(pf::util::concatenate("ELF file loaded: ", elf_file_path));
                }
                catch (const std::out_of_range &)
                {
                    XREPORT_FATAL(pf::util::concatenate("Reader could not load ELF file: ", elf_file_path));
                }
            }
        } while (pos != std::string::npos);
    }
    else
    {
        XREPORT_FATAL(
            pf::util::concatenate("No ELF files found in ", etiss::cfg().get<std::string>("vp.elf_file", ""), "."));
    }
}

#endif // __COMMON_VP_SOC_IMPL_HPP__
