// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "vp/rtlcpu.h"
#include "vp/transmuxer.h"
#include "fivpcore.hpp"

RTLCPU::RTLCPU(sc_module_name name, etiss_sc::CPUParams &&params, fivp::FIVPCore const &core)
    : etiss_sc::CPUBase(name, std::move(params))
    , fivpcore_(core)
    , rtl_(std::make_shared<VRTLMODAPI>("vRTLmod"))
{
    reset_inverter_.in(rst_i_);
    reset_inverter_.out(rst_n_);
}

void RTLCPU::setup(fivp::mux_rtlcpu_ports_t<N_IRQ_LINES, N_BOOT_ADDR_BITS> &signals,
                   fivp::mux_cpu_sockets_t<TransMuxer> &sockets)
{
    auto &core = rtl_->vrtl_;
    core.clk_i(clk_i_);
    core.rst_ni(rst_n_);
    core.boot_addr_i(signals.boot_addr_);
    core.pipeline_logging_en_i(pipeline_logging_enable_);
    core.switch_and_tandem_en_i(signals.switch_and_tandem_enable_);
    core.instr_req_o(instr_signals_.req);
    core.instr_addr_o(instr_signals_.addr);
    core.instr_gnt_i(instr_signals_.gnt);
    core.instr_rvalid_i(instr_signals_.rvalid);
    core.instr_rdata_i(instr_signals_.rdata);
    core.instr_err_i(instr_signals_.err);
    core.data_req_o(data_signals_.req);
    core.data_we_o(data_signals_.we);
    core.data_addr_o(data_signals_.addr);
    core.data_wdata_o(data_signals_.wdata);
    core.data_be_o(data_signals_.be);
    core.data_gnt_i(data_signals_.gnt);
    core.data_rvalid_i(data_signals_.rvalid);
    core.data_rdata_i(data_signals_.rdata);
    core.data_err_i(data_signals_.err);
    instr_signals_.connect(instr_bridge_);
    data_signals_.connect(data_bridge_);
    instr_bridge_.clk(clk_i_);
    data_bridge_.clk(clk_i_);
    instr_bridge_.resetn(rst_n_);
    data_bridge_.resetn(rst_n_);
    instr_bridge_.socket_.bind(sockets.instr_sock_t_);
    data_bridge_.socket_.bind(sockets.data_sock_t_);
    instr_signals_.we.write(false);
    instr_signals_.be.write(15);
    instr_signals_.wdata.write(0);
    pipeline_logging_enable_.write(true);
    signals.boot_addr_.write(fivpcore_.get_boot_addr());
}

void RTLCPU::bindIRQ(size_t id, sc_signal<bool> &irq) const
{
    if (id >= N_IRQ_LINES)
        XREPORT_FATAL("Uquintus interrupt index outside supported range");
    auto &core = rtl_->vrtl_;
    switch (id)
    {
    case 3:
        core.irq_software_i(irq);
        break;
    case 7:
        core.irq_timer_i(irq);
        break;
    case 11:
        core.irq_external_i(irq);
        break;
    default:
        break;
    }
}
