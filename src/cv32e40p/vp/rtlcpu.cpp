// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cv32e40p/vp/rtlcpu.cpp
/// @date 2023-04-03
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "vp/rtlcpu.h"
#include "etiss-sc/tlm/generic/cpu.h"

#include "multilevel/cpu_mux_base.hpp"

#include "Vcv32e40p_top_vrtlmodapi.hpp"
#include "Vcv32e40p_top.h"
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

void RTLCPU::setup(fivp::mux_rtlcpu_ports_t</*N_IRQ:*/ 12, /*BOOT_ADDR_WIDTH:*/ 32> &mux_signals,
                   fivp::mux_cpu_sockets_t<TransMuxer> &mux_sockets)
{
    // auto core = &(api.vrtl_);
    auto core = &(rtl_->vrtl_);

    // if (!core)
    //     XREPORT_FATAL("failed to create Cv32e40p-CPUCore in Cv32e40p_RTLCPU::setup()");

    // auto instr_bridge_signals =
    //     std::make_shared<INSTR_BRIDGE_SIGNALS_TYPE>(("instr_bridge_signals_" + std::to_string(cpu_id_)).c_str());
    // auto data_bridge_signals =
    //     std::make_shared<DATA_BRIDGE_SIGNALS_TYPE>(("data_bridge_signals_" + std::to_string(cpu_id_)).c_str());

    core->clk_i(clk_i_);
    core->rst_ni(rst_n_);

    core->instr_req_o(instr_bridge_signals_.req);
    core->instr_gnt_i(instr_bridge_signals_.gnt); //< automatically grant on request
    core->instr_addr_o(instr_bridge_signals_.addr);
    core->instr_rdata_i(instr_bridge_signals_.rdata);
    core->instr_rvalid_i(instr_bridge_signals_.rvalid);

    core->data_req_o(data_bridge_signals_.req);
    core->data_gnt_i(data_bridge_signals_.gnt); //< automatically grant on request
    core->data_rvalid_i(data_bridge_signals_.rvalid);
    core->data_rdata_i(data_bridge_signals_.rdata);
    core->data_addr_o(data_bridge_signals_.addr);
    core->data_we_o(data_bridge_signals_.we);
    core->data_be_o(data_bridge_signals_.be);
    core->data_wdata_o(data_bridge_signals_.wdata);

    // Hierarchical interrupt port binding (the binding order is important!))
    // already done in CpuMultiplexerStructure::setup()
    // core->irq_software_i(core_irq_srcs_[3]);
    // core->irq_timer_i(core_irq_srcs_[7]);
    // core->irq_external_i(core_irq_srcs_[11]);

    core->fetch_enable_i(vrtl_signals_.fetch_enable);
    core->scan_cg_en_i(vrtl_signals_.scan_cg_en);
    core->irq_fast_i(vrtl_signals_.irq_fast);
    core->hart_id_i(vrtl_signals_.hart_id);
    core->pipeline_logging_en_i(vrtl_signals_.pipeline_logging_enable);

    core->boot_addr_i(mux_signals.boot_addr_);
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
    : fivp::ISSCPU(name, std::move(cpu_params), fivpcore.frontend().get_boot_mode(), DebugAccessPolicy{ false, true })
{
}
