// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file rtlcpu.cpp
/// @date 2023-11-20
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "vp/rtlcpu.h"
#include "etiss-sc/tlm/generic/cpu.h"

#include "multilevel/cpu_mux_base.hpp"

#include "Vcv32e40s_vrtlmodapi.hpp"
#include "Vcv32e40s.h"
#include "fivpcore.hpp"

#include "util/logging.hpp"

RTLCPU::RTLCPU(sc_core::sc_module_name name, etiss_sc::CPUParams &&cpu_params, fivp::FIVPCore const &fivpcore)
    : etiss_sc::CPUBase(name, std::move(cpu_params))
    , rtl_(std::make_shared<VRTLMODAPI>("vRTLmod"))
    , instr_bridge_("instr_bridge")
    , data_bridge_("data_bridge")
    , instr_bridge_signals_("instr_bridge_signals")
    , data_bridge_signals_("data_bridge_signals")
    , fivpcore_{ fivpcore }
{
    reset_sig_inverter_.in(rst_i_);
    reset_sig_inverter_.out(rst_n_);

    // etiss_sc::CPUBase::data_sock_i_ = std::make_unique<tlm::tlm_initiator_socket<>>("data_socket");
    // etiss_sc::CPUBase::instr_sock_i_ = std::make_unique<tlm::tlm_initiator_socket<>>("instr_socket");
}

void RTLCPU::setup(fivp::mux_rtlcpu_ports_t<N_IRQ_LINES, N_BOOT_ADDR_BITS> &mux_signals,
                   fivp::mux_cpu_sockets_t<TransMuxer> &mux_sockets)
{
    // auto core = &(api.vrtl_);
    auto core = &(rtl_->vrtl_);

    core->clk_i(clk_i_);
    core->rst_ni(rst_n_);

    core->instr_req_o(instr_bridge_signals_.req);
    core->instr_reqpar_o(instr_bridge_signals_.reqpar);
    core->instr_gnt_i(instr_bridge_signals_.gnt);       //< automatically grant on request
    core->instr_gntpar_i(instr_bridge_signals_.gntpar); //< automatically grant on request
    core->instr_addr_o(instr_bridge_signals_.addr);
    core->instr_achk_o(instr_bridge_signals_.achk);
    core->instr_rdata_i(instr_bridge_signals_.rdata);
    core->instr_rchk_i(instr_bridge_signals_.rchk);
    core->instr_rvalid_i(instr_bridge_signals_.rvalid);
    core->instr_rvalidpar_i(instr_bridge_signals_.rvalidpar);
    core->instr_memtype_o(instr_bridge_signals_.memtype);
    core->instr_prot_o(instr_bridge_signals_.prot);
    core->instr_dbg_o(instr_bridge_signals_.dbg);
    core->instr_err_i(instr_bridge_signals_.err);

    core->data_req_o(data_bridge_signals_.req);
    core->data_reqpar_o(data_bridge_signals_.reqpar);
    core->data_gnt_i(data_bridge_signals_.gnt);       //< automatically grant on request
    core->data_gntpar_i(data_bridge_signals_.gntpar); //< automatically grant on request
    core->data_rvalid_i(data_bridge_signals_.rvalid);
    core->data_rvalidpar_i(data_bridge_signals_.rvalidpar);
    core->data_rdata_i(data_bridge_signals_.rdata);
    core->data_rchk_i(data_bridge_signals_.rchk);
    core->data_addr_o(data_bridge_signals_.addr);
    core->data_achk_o(data_bridge_signals_.achk);
    core->data_we_o(data_bridge_signals_.we);
    core->data_be_o(data_bridge_signals_.be);
    core->data_wdata_o(data_bridge_signals_.wdata);
    core->data_memtype_o(data_bridge_signals_.memtype);
    core->data_prot_o(data_bridge_signals_.prot);
    core->data_dbg_o(data_bridge_signals_.dbg);
    core->data_err_i(data_bridge_signals_.err);

    core->scan_cg_en_i(vrtl_signals_.scan_cg_en);
    // Hierarchical interrupt port binding (the binding order is important!))
    // already done in CpuMultiplexerStructure::setup()
    // core->irq_software_i(vrtl_signals_.irq_software);
    // core->irq_timer_i(vrtl_signals_.irq_timer);
    // core->irq_external_i(vrtl_signals_.irq_external);
    core->fetch_enable_i(vrtl_signals_.fetch_enable);
    core->irq_fast_i(vrtl_signals_.irq_fast);
    core->boot_addr_i(mux_signals.boot_addr_);
    core->hart_id_i(vrtl_signals_.hart_id);

    core->alert_major(vrtl_signals_.alert_major);
    core->alert_minor(vrtl_signals_.alert_minor);

    core->pipeline_logging_en_i(vrtl_signals_.pipeline_logging_enable);
    core->switch_and_tandem_en_i(mux_signals.switch_and_tandem_enable_);

    // auto instr_bridge = std::make_shared<INSTR_BRIDGE_TYPE>(("instr_bridge_" + std::to_string(cpu_id_)).c_str());
    instr_bridge_signals_.connect(instr_bridge_);
    instr_bridge_.clk(clk_i_);
    instr_bridge_.resetn(rst_n_);

    // auto data_bridge = std::make_shared<DATA_BRIDGE_TYPE>(("data_bridge_" + std::to_string(cpu_id_)).c_str());
    data_bridge_signals_.connect(data_bridge_);
    data_bridge_.clk(clk_i_);
    data_bridge_.resetn(rst_n_);

    /**********************************************************************************
     * Hierarchical binding (the binding order is important!):                        *
     * The simple_initiator_socket of the data bridge (child module) is bound to the  *
     * tlm_initiator_socket of the CPU (parent module). The parent's initiator socket *
     * is inherited from the abstract CPU base class.                                 *
     * Same is done for the instruction bridge.                                       *
     *                                                                                *
     * For reference see: TLM_2_0_LRM.pdf: 6.2.4.l (p.66)                             *
     **********************************************************************************/
    data_bridge_.socket_.bind(mux_sockets.data_sock_t_);
    instr_bridge_.socket_.bind(mux_sockets.instr_sock_t_);

    // v--- possibly problematic because kernel not started yet?
    vrtl_signals_.fetch_enable.write(1);
    vrtl_signals_.scan_cg_en.write(0);
    vrtl_signals_.irq_fast.write(0);
    // The boot address is shared with the multiplexer and selected by the VP configuration.
    vrtl_signals_.hart_id.write(0);
    vrtl_signals_.pipeline_logging_enable.write(1);

    mux_signals.boot_addr_.write(fivpcore_.get_boot_addr());
}

/*************************************************************************
 * Function bindIRQ is inherited from base_cpu.h as a const function.    *
 * This could be changed but would subsequently lead to changes in soc.h *
 *************************************************************************/
void RTLCPU::bindIRQ(size_t id, sc_core::sc_signal<bool> &irq) const
{
    if (id >= getNumIRQs())
        XREPORT_FATAL("not enough interrupts in RTLCPU::bindIRQ()");

    auto core = &(rtl_->vrtl_);
    if (auto core = &(rtl_->vrtl_))
    {
        switch (id)
        {
        case 3:
            core->irq_software_i(irq);
            break;
        case 7:
            core->irq_timer_i(irq);
            break;
        case 11:
            core->irq_external_i(irq);
            break;
        default:
            fivp::util::logging::LOG_WARNING(
                "RTLCPU::bindIRQ(): No RTL representative for the requested interrupt line [", std::to_string(id), "]");
            break;
        }
    }
    else
    {
        fivp::util::logging::LOG_FATAL(
            "Nothing to connect interrupt line to. RTL not yet created in RTLCPU::bindIRQ()");
    }
}

ISSCPU::ISSCPU(sc_core::sc_module_name name, etiss_sc::CPUParams &&cpu_params, fivp::FIVPCore const &fivpcore)
    : fivp::ISSCPU(name, std::move(cpu_params), fivpcore.frontend().get_boot_mode(), DebugAccessPolicy{ true, false })
{
}
