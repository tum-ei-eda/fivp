// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file vp_impl.hpp
/// @date 2023-11-21
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_VP_VP_IMPL_HPP__
#define __COMMON_VP_VP_IMPL_HPP__

#include "etiss-sc/tlm/base/soc.h"
#include "vp.hpp"

#include "fivpcore.hpp"
#include "soc.hpp"
#include "vp/soc_impl.hpp"

#include "uart.h"
#include "etiss-sc/tlm/generic/mem.h"

#include "experimental/external_uart_device.h"
#include "etiss-sc/utils/config.h"

#include "fivpcore.hpp"

template <typename transmuxer_t, typename rtl_trace_t, size_t N_TRANSMUXER_TLM_SOCKETS>
FIVP<transmuxer_t, rtl_trace_t, N_TRANSMUXER_TLM_SOCKETS>::FIVP(const etiss_sc::Config &cfg,
                                                                etiss::Initializer *etiss_init,
                                                                fivp::FIVPCore const &fivpcore)
    : VP(cfg, etiss_init, fivpcore)
{
    FISoCParams fi_soc_params;
    // cpu1 is a cpu with an etiss core
    fi_soc_params.cpu_etiss_params_.etiss_init_ = etiss_init;
    fi_soc_params.cpu_etiss_params_.name_ = cfg.getSubConfig("cpu1").get<std::string>("name");
    fi_soc_params.cpu_etiss_params_.num_irqs_ = cfg.getSubConfig("cpu").get<size_t>("irqs");
    fi_soc_params.cpu_etiss_params_.irq_handler_type_ = etiss::EDGE_TRIGGERED;
    // cpu2 is a cpu with the primary vrtl core
    fi_soc_params.cpu_vrtl_params_.etiss_init_ = nullptr;
    fi_soc_params.cpu_vrtl_params_.name_ = cfg.getSubConfig("cpu2").get<std::string>("name");
    fi_soc_params.cpu_vrtl_params_.num_irqs_ = cfg.getSubConfig("cpu").get<size_t>("irqs");
    fi_soc_params.cpu_vrtl_params_.irq_handler_type_ = etiss::EDGE_TRIGGERED;
    // cpu3 is a cpu with the reference vrtl core for validation purposes
    fi_soc_params.cpu_vrtl_reference_params_.etiss_init_ = nullptr;
    fi_soc_params.cpu_vrtl_reference_params_.name_ = cfg.getSubConfig("cpu3").get<std::string>("name");
    fi_soc_params.cpu_vrtl_reference_params_.num_irqs_ = cfg.getSubConfig("cpu").get<size_t>("irqs");
    fi_soc_params.cpu_vrtl_reference_params_.irq_handler_type_ = etiss::EDGE_TRIGGERED;

    fi_soc_params.dram_params_.base_addr_ = cfg.getSubConfig("dram").get<uint64_t>("start");
    fi_soc_params.dram_params_.size_ = cfg.getSubConfig("dram").get<size_t>("size");
    fi_soc_params.dram_params_.has_ram_ = true;
    fi_soc_params.dram_params_.is_rom_ = false;
    fi_soc_params.dram_params_.ACCESS_TIME =
        sc_core::sc_time(cfg.getSubConfig("dram").get<unsigned>("delay_ps"), sc_core::SC_PS);

    fi_soc_params.rom_enabled_ = cfg.getSubConfig("rom").get<bool>("enabled");
    if (fi_soc_params.rom_enabled_)
    {
        fi_soc_params.rom_params_.base_addr_ = cfg.getSubConfig("rom").get<uint64_t>("start");
        fi_soc_params.rom_params_.size_ = cfg.getSubConfig("rom").get<size_t>("size");
        fi_soc_params.rom_params_.has_ram_ = false;
        fi_soc_params.rom_params_.is_rom_ = true;
        fi_soc_params.rom_params_.ACCESS_TIME =
            sc_core::sc_time(cfg.getSubConfig("rom").get<unsigned>("delay_ps"), sc_core::SC_PS);
    }

    fi_soc_params.uart_params_.base_addr = cfg.getSubConfig("uart").get<uint64_t>("start");
    fi_soc_params.uart_params_.size = cfg.getSubConfig("uart").get<size_t>("size");
    fi_soc_params.uart_params_.num_irqs = cfg.getSubConfig("uart").get<size_t>("irqs");
    fi_soc_params.uart_params_.num_regs = cfg.getSubConfig("uart").get<size_t>("regs");

    fi_soc_params.timer_params_.base_addr = cfg.getSubConfig("timer").get<uint64_t>("start");
    fi_soc_params.timer_params_.size = cfg.getSubConfig("timer").get<size_t>("size");
    fi_soc_params.timer_params_.num_irqs = cfg.getSubConfig("timer").get<size_t>("irqs");
    fi_soc_params.timer_params_.num_regs = cfg.getSubConfig("timer").get<size_t>("regs");

    fi_soc_params.clint_params_.base_addr = cfg.getSubConfig("clint").get<uint64_t>("start");
    fi_soc_params.clint_params_.size = cfg.getSubConfig("clint").get<size_t>("size");
    fi_soc_params.clint_params_.num_irqs = cfg.getSubConfig("clint").get<size_t>("irqs");
    fi_soc_params.clint_params_.num_regs = cfg.getSubConfig("clint").get<size_t>("regs");

    fi_soc_params.plic_params_.base_addr = cfg.getSubConfig("plic").get<uint64_t>("start");
    fi_soc_params.plic_params_.size = cfg.getSubConfig("plic").get<size_t>("size");
    fi_soc_params.plic_params_.num_irqs = cfg.getSubConfig("plic").get<size_t>("irqs");
    fi_soc_params.plic_params_.num_regs = cfg.getSubConfig("plic").get<size_t>("regs");

    fivp::CpuMuxParams cpu_mux_params{};
    cpu_mux_params.name_ = cfg.getSubConfig("cpu").get<std::string>("name");
    cpu_mux_params.num_irqs_ = cfg.getSubConfig("cpu").get<size_t>("irqs");
    cpu_mux_params.irq_handler_type_ = etiss::EDGE_TRIGGERED;
    cpu_mux_params.etiss_init_ = etiss_init;

    if (auto soc = fivpcore_.createSoC<FISoC<transmuxer_t, rtl_trace_t, N_TRANSMUXER_TLM_SOCKETS>, FISoCParams>(
            ID_SOC, std::move(fi_soc_params), std::move(soc_params_), std::move(cpu_mux_params)))
    {
        soc_ = std::move(soc);
    }
    else
    {
        SC_REPORT_FATAL(ID_VP, "soc couldn't be created properly");
    }
    // soc_ = std::make_unique<FISoC<transmuxer_t>>(ID_SOC, std::move(fi_soc_params), std::move(soc_params_), fivpcore);

    auto freq_ps = cfg.getSubConfig("vp").get<double>("freq_ps");
    freq_ = sc_core::sc_time{ freq_ps, sc_core::SC_PS };

    auto mode = cfg.getSubConfig("term").get<std::string>("mode");
    sc_core::sc_time scan_period(cfg.getSubConfig("term").get<double>("scan_period_ns"), sc_core::SC_NS);
    if (!(mode == "file" || mode == "fifo"))
    {
        uart_device_ = std::make_unique<vpvper::pulpino::ExternalUARTDevice>(
            cfg.getSubConfig("term").get<std::string>("name").c_str(), scan_period);
    }
    else
    {
        uart_device_ = std::make_unique<vpvper::pulpino::ExternalUARTDeviceFileStream>(
            cfg.getSubConfig("term").get<std::string>("name").c_str(), scan_period,
            cfg.getSubConfig("term").get<std::string>("out_fpath"),
            cfg.getSubConfig("term").get<std::string>("in_fpath"), (mode == "fifo"));
    }
}

template <typename transmuxer_t, typename rtl_trace_t, size_t N_TRANSMUXER_TLM_SOCKETS>
void FIVP<transmuxer_t, rtl_trace_t, N_TRANSMUXER_TLM_SOCKETS>::setup(
    vrtlfi::plugin::TlmTrace<N_TRANSMUXER_TLM_SOCKETS> *tlmtrace, rtl_trace_t *rtltrace_faulty,
    rtl_trace_t *rtltrace_ref)
{
    reset_gen_.rst_o_(rst_);

    auto soc = dynamic_cast<FISoC<transmuxer_t, rtl_trace_t, N_TRANSMUXER_TLM_SOCKETS> *>(soc_.get());
    if (!soc)
    {
        SC_REPORT_FATAL(ID_VP, "soc couldn't be setup properly");
    }
    soc->clk_i_(clk_);
    soc->rst_i_(rst_);
    soc->setup(tlmtrace, rtltrace_faulty, rtltrace_ref);

    soc_->connectExternalDevice<vpvper::pulpino::UART<etiss_sc::SoC>>("uart_if", &(uart_device_->sock_t_),
                                                                      &(uart_device_->sock_i_));
}

#endif // __COMMON_VP_VP_IMPL_HPP__
