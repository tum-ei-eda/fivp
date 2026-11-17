// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

#include "vp/rtlcpu.h"
#include "vp/transmuxer.h"
#include "fivpcore.hpp"
#include "util/logging.hpp"

RTLCPU::RTLCPU(sc_module_name name, etiss_sc::CPUParams &&params, fivp::FIVPCore const &core)
    : etiss_sc::CPUBase(name, std::move(params))
    , fivpcore_(core)
    , rtl_(std::make_shared<VRTLMODAPI>("vRTLmod"))
    , bridge_("axi_bridge")
    , bridge_signals_("axi_signals")
{
    inverter_.in(rst_i_);
    inverter_.out(rst_n_);
}
void RTLCPU::setup(fivp::mux_rtlcpu_ports_t<N_IRQ_LINES, N_BOOT_ADDR_BITS> &signals,
                   fivp::mux_cpu_sockets_t<TransMuxer> &sockets)
{
    auto &core = rtl_->vrtl_;
    core.clk_i(clk_i_);
    core.rst_ni(rst_n_);
    core.boot_addr_i(signals.boot_addr_);
    core.hart_id_i(hart_id_);
    core.debug_req_i(debug_req_);
    core.pipeline_logging_en_i(pipeline_logging_enable_);
    core.switch_and_tandem_en_i(signals.switch_and_tandem_enable_);
    bridge_.clk(clk_i_);
    bridge_.resetn(rst_n_);
    bridge_signals_.connect(core);
    // AXI4 autoconnect omits the wrapper's compatibility-only AXI3 WID output.
    core.wid(bridge_signals_.wid);
    bridge_signals_.connect(bridge_);
    bridge_.socket.bind(sockets.data_sock_t_);
    unused_instr_.bind(sockets.instr_sock_t_);
    hart_id_.write(0);
    debug_req_.write(false);
    pipeline_logging_enable_.write(true);
    signals.boot_addr_.write(fivpcore_.get_boot_addr());
}
void RTLCPU::bindIRQ(size_t id, sc_signal<bool> &irq) const
{
    if (id >= N_IRQ_LINES)
        XREPORT_FATAL("CVA6 interrupt index outside supported range");
    auto &core = rtl_->vrtl_;
    switch (id)
    {
    case 3:
        core.ipi_i(irq);
        break;
    case 7:
        core.time_irq_i(irq);
        break;
    case 9:
        core.sip_irq_i(irq);
        break;
    case 11:
        core.mip_irq_i(irq);
        break;
    default:
        break; // Reserved IRQ lines have no CVA6 input.
    }
}
