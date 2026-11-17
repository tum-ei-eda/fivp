// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cv32e40p/vp/transmuxer_bhv_switchup.cpp
/// @date 2023-08-21
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "vp/transmuxer.h"
#include "fivpcore.hpp"
#include "multilevel/fault_injector.hpp"

#include "multilevel/mut_struct_impl.hpp"
#include "multilevel/cpu_mux_behavior.hpp"

#include "vp/rtlcpu.h"
#include "multilevel/switch_system.hpp"

#include "util/logging.hpp"

MuxEvent_type TransMuxer::do_switch_down(void)
{
    static auto &faulty_clk = get_faulty_signals().clk_;
    static auto &ref_clk = get_reference_signals().clk_;
    static auto &iss_clk = get_iss_signals().clk_;
    static auto &faulty_rst = get_faulty_signals().rst_;
    static auto &ref_rst = get_reference_signals().rst_;
    static auto &iss_rst = get_iss_signals().rst_;

    static auto &faulty_irq = get_faulty_signals().irq_;
    static auto &ref_irq = get_reference_signals().irq_;
    static auto &iss_irq = get_iss_signals().irq_;

    static auto &faulty_boot_addr = get_faulty_signals().boot_addr_;
    static auto &ref_boot_addr = get_reference_signals().boot_addr_;

    static auto &faulty_switch_and_tandem_enable = get_faulty_signals().switch_and_tandem_enable_;
    static auto &ref_switch_and_tandem_enable = get_reference_signals().switch_and_tandem_enable_;

    static auto &iss_cpu = get_iss_cpu();
    static auto &faultyRTL_cpu = get_faultyRTL_cpu();
    static auto &referenceRTL_cpu = get_referenceRTL_cpu();

    if (fivpcore_.frontend().get_boot_mode() != +Boot_type::FAST_FORWARD_ISS)
    {
        return MuxEvent_type::MUX_SWITCH_ERROR;
    }
    else // if (fivpcore_.frontend().get_boot_mode() == +Boot_type::FAST_FORWARD_ISS)
    {
        // wait until iss cpu is woken up after interrupt
        while (iss_cpu_paused_on_interrupt_ || pending_interrupt_)
            wait(clk_i_.negedge_event());

        // all incoming interrupts after this point must wait
        switch_status_ = SwitchStatus::switch_down_pending;

        faulty_switch_and_tandem_enable.write(1);
        ref_switch_and_tandem_enable.write(1);
        // the switch down configurator forces the switch down address to be word aligned
        // while (read_corresponding_iss_reg<uint32_t>(vrtl_core_.IP) % 4 != 0)
        //     wait(clk_i_.negedge_event()); // vrtl core can only boot on 4 bit aligned addresses

#if defined(DEBUG_EVENTS)
        fivp::util::logging::LOG_DEBUG(std::to_string(fivpcore_.get_time<fivp::cc_t>()),
                                       " ==================================== Switch triggered");
#endif
        // freeze iss cpu and wait until vrtl_ref_core has caught up with iss
        // iss_cpu.freeze_cpu(); not needed this is called by the ETISS coroutine SwitchSystemRoutine
        iss_cpu_paused_on_switch_ = true;

        // start switch
        switch_status_ = SwitchStatus::switching_down;

#if defined(DEBUG_EVENTS)
        fivp::util::logging::LOG_DEBUG(std::to_string(fivpcore_.get_time<fivp::cc_t>()),
                                       " ==================================== Switch started");
#endif
        // reset vrtl_core
        if (sim_mode_ == SimulationMode::switch_with_ref)
        {
            // we only need to reset/jumpstart the faulty core.
            faulty_rst = true;
            for (int i = 5; i > 0; i--)
            {
                wait(clk_i_.negedge_event());
            }
            faulty_rst = false;
        }
        else
        {
            // we need to reset/jumpstart both cores, faulty and reference.
            faulty_rst = true;
            ref_rst = true;
            for (int i = 5; i > 0; i--)
            {
                wait(clk_i_.negedge_event());
            }
            faulty_rst = false;
            ref_rst = false;
        }
#if defined(DEBUG_EVENTS)
        fivp::util::logging::LOG_DEBUG(std::to_string(fivpcore_.get_time<fivp::cc_t>()), " Switch executed");
#endif

        // copy GPRs and CSRs from iss to vrtl_core
        for (auto &gpr : vrtl_core_.GPR)
            gpr.second.write(read_corresponding_iss_reg<uint32_t>(gpr.second));

        for (auto &csr : vrtl_core_.CSR)
            csr.second.write(read_corresponding_iss_reg<uint32_t>(csr.second));

        (faulty_boot_addr).write(read_corresponding_iss_reg<uint32_t>(vrtl_core_.IP));

        if (sim_mode_ == SimulationMode::switch_without_ref)
        {
            // we need to reset/jumpstart both cores, faulty and reference.
            // also the boot address has to be set to the current instruction pointer
            for (auto &gpr : vrtl_ref_core_.GPR)
                gpr.second.write(read_corresponding_iss_reg<uint32_t>(gpr.second));

            for (auto &csr : vrtl_ref_core_.CSR)
                csr.second.write(read_corresponding_iss_reg<uint32_t>(csr.second));

            (ref_boot_addr).write(read_corresponding_iss_reg<uint32_t>(vrtl_ref_core_.IP));
        }
        std::stringstream ss;

        ss << std::dec << fivpcore_.get_time<fivp::cc_t>() << " vrlt(IP)" << vrtl_core_.IP.read() << std::endl;
        ss << std::dec << fivpcore_.get_time<fivp::cc_t>() << " vrlt_ref(IP)" << vrtl_ref_core_.IP.read() << std::endl;
        ss << std::dec << fivpcore_.get_time<fivp::cc_t>() << " etiss(IP)"
           << read_corresponding_iss_reg<uint32_t>(vrtl_core_.IP) << std::endl;
        ss << std::dec << fivpcore_.get_time<fivp::cc_t>() << " etiss_ref(IP)"
           << read_corresponding_iss_reg<uint32_t>(vrtl_ref_core_.IP) << std::endl;

        ss << std::dec << fivpcore_.get_time<fivp::cc_t>() << " ==================================== States copied";
        fivp::util::logging::LOG_INFO(ss.str());

        int timeout_ctr = 10;
        while (!iss_cpu_and_vrtl_cpu_aligned(&vrtl_core_))
        {
#if defined(DEBUG)
            for (auto &gpr : vrtl_ref_core_.GPR)
            {
                std::stringstream ss;
                ss << "rtl_gpr[" << gpr.first << "]" << std::hex << gpr.second.read() << std::dec << " | ";
                ss << "iss_gpr[" << gpr.first << "]" << std::hex << read_corresponding_iss_reg<uint32_t>(gpr.second)
                   << std::dec << std::endl;
                fivp::util::logging::LOG_DEBUG(ss.str());
            }
#endif
            if (!CpuMultiplexerStructureBase::wait_event_syncedfivp(clk_i_.negedge_event()))
            {
                // FIVP stopped
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_CHECKPOINT_CREATE);
                return MuxEvent_type::CHECKPOINT_REFERENCE_RUN_ERROR;
            }
        }
        // if faulty core is now aligned with the iss, the reference core must be, too.
        assert(iss_cpu_and_vrtl_cpu_aligned(&vrtl_ref_core_) && "Faulty and Reference Cores misaligned!");

        vrtl_mem_interaction_disabled_ = false;

        ss.str("");
        ss << std::dec << fivpcore_.get_time<fivp::cc_t>() << " vrtl(IP)" << vrtl_core_.IP.read() << std::endl;
        ss << std::dec << fivpcore_.get_time<fivp::cc_t>() << " vrtl_ref(IP)" << vrtl_ref_core_.IP.read() << std::endl;
        ss << std::dec << fivpcore_.get_time<fivp::cc_t>() << " etiss(IP)"
           << read_corresponding_iss_reg<uint32_t>(vrtl_core_.IP) << std::endl;
        ss << std::dec << fivpcore_.get_time<fivp::cc_t>() << " etiss_ref(IP)"
           << read_corresponding_iss_reg<uint32_t>(vrtl_ref_core_.IP);
        fivp::util::logging::LOG_INFO(ss.str());
#if defined(DEBUG_EVENTS)
        fivp::util::logging::LOG_DEBUG(std::to_string(fivpcore_.get_time<fivp::cc_t>()),
                                       " ==================================== Switch finished");
#endif

        // Set MTVEC CSR again because it is reset during booting
        vrtl_core_.CSR.at(773).write(read_corresponding_iss_reg<uint32_t>(vrtl_core_.CSR.at(773)));
        if (sim_mode_ == SimulationMode::switch_without_ref)
        {
            vrtl_ref_core_.CSR.at(773).write(read_corresponding_iss_reg<uint32_t>(vrtl_ref_core_.CSR.at(773)));
        }
        // switch finished
        switch_status_ = SwitchStatus::test_active;
    }

    return MuxEvent_type::MUX_SWITCH_DOWN_DONE;
}

void TransMuxer::handle_interrupt() // SC_THREAD
{
    // TODO: optimize this block, statics might not be a good idea >>>>
    static auto &faulty_clk = get_faulty_signals().clk_;
    static auto &ref_clk = get_reference_signals().clk_;
    // static auto &iss_clk = get_iss_signals().clk_; // there is no iss_clk in that sense
    static auto &faulty_rst = get_faulty_signals().rst_;
    static auto &ref_rst = get_reference_signals().rst_;
    static auto &iss_rst = get_iss_signals().rst_;

    static auto &faulty_irq = get_faulty_signals().irq_;
    static auto &ref_irq = get_reference_signals().irq_;
    static auto &iss_irq = get_iss_signals().irq_;

    static auto &faulty_boot_addr = get_faulty_signals().boot_addr_;
    static auto &ref_boot_addr = get_reference_signals().boot_addr_;

    static auto &faulty_switch_and_tandem_enable = get_faulty_signals().switch_and_tandem_enable_;
    static auto &ref_switch_and_tandem_enable = get_reference_signals().switch_and_tandem_enable_;

    static auto &iss_cpu = get_iss_cpu();
    unsigned long switch_cycle = fivpcore_.get_switch_cycle();
    // <<<

    int interrupt_id = -1;
    bool interrupt_during_switch = false;

    while (true)
    {
        // wait for an interrupt to occur
        wait(irq_i_[0].posedge_event() | irq_i_[1].posedge_event() | irq_i_[2].posedge_event() |
             irq_i_[3].posedge_event() | irq_i_[4].posedge_event() | irq_i_[5].posedge_event() |
             irq_i_[6].posedge_event() | irq_i_[7].posedge_event() | irq_i_[8].posedge_event() |
             irq_i_[9].posedge_event() | irq_i_[10].posedge_event() | irq_i_[11].posedge_event());

        // find out the id of the interrupt
        for (size_t i = 0; i < irq_i_.size(); i++)
        {
            if (irq_i_[i].event())
            {
                interrupt_id = i;
                break;
            }
        }

#if defined(DEBUG_EVENTS)
        fivp::util::logging::LOG_DEBUG(std::to_string(fivpcore_.get_time<fivp::cc_t>()),
                                       " ==================================== Interrupt occured");
#endif
        // wait until iss cpu is woken up after switch
        while (switch_status_ == SwitchStatus::switch_down_pending || switch_status_ == SwitchStatus::switching_down)
        {
            wait(clk_i_.negedge_event());
            interrupt_during_switch = true;
        }

        // an incoming switch after this point must wait
        pending_interrupt_ = true;

        // if interrupt occured during a switch, wait an extra cycle
        if (interrupt_during_switch)
        {
            wait(clk_i_.negedge_event());
            interrupt_during_switch = false;
        }

        // wait for memory interactions to finish
        while (iss_cpu_paused_on_mem_read_write_)
            wait(clk_i_.negedge_event());

#if defined(DEBUG_EVENTS)
        fivp::util::logging::LOG_DEBUG(std::to_string(fivpcore_.get_time<fivp::cc_t>()),
                                       " ==================================== Interrupt raised");
#endif
        // iss_cpu: interrupt must be triggered before the iss cpu is frozen to allow smooth resuming afterwards
        (iss_irq)[interrupt_id].write(true);

        if (switch_status_ != SwitchStatus::fast_forward_iss && switch_status_ != SwitchStatus::converge_iss)
        {

            // freeze iss cpu and wait until vrtl_core has catched up with iss
            if (sim_mode_ == SimulationMode::tandem || sim_mode_ == SimulationMode::switch_with_ref ||
                (sim_mode_ == SimulationMode::switch_without_ref))
            {
                iss_cpu.freeze_cpu();
                pending_interrupt_ = false;
                iss_cpu_paused_on_interrupt_ = true;

                // test whether iss_cpu and vrtl_cpu are already aligned, if not wait for them to be aligned
                while (!(blocking_data_status_ == BufferStatus::free &&
                         ((iss_cpu_and_vrtl_cpu_aligned(&vrtl_core_) && vrtl_core_.id_valid.read() &&
                           vrtl_core_.ex_ready.read()) ||
                          (switch_status_ == SwitchStatus::fast_forward_iss &&
                           iss_cpu_and_vrtl_cpu_aligned(&vrtl_ref_core_) && vrtl_ref_core_.id_valid.read() &&
                           vrtl_ref_core_.ex_ready.read()))))
                {
                    wait(clk_i_.negedge_event());
                }
            }

            // raise interrupt for vrtl core(s)
            (faulty_irq)[interrupt_id].write(true);
            (ref_irq)[interrupt_id].write(true);

            // flush the vrtl pipeline manually and copy PC to MEPC manually to ensure that vrtl_core and iss stopped on
            // exactly the same instruction
            if (sim_mode_ == SimulationMode::tandem || sim_mode_ == SimulationMode::switch_with_ref ||
                (sim_mode_ == SimulationMode::switch_without_ref))
            {
#if defined(DEBUG_EVENTS)
                std::stringstream ss;
                ss << fivpcore_.get_time<fivp::cc_t>() << " ==================================== ETISS MEPC 0x"
                   << std::hex << read_corresponding_iss_reg<uint32_t>(vrtl_core_.IP) << std::endl;
                fivp::util::logging::LOG_DEBUG(ss.str());
#endif
                vrtl_mem_interaction_disabled_ =
                    true; // setting id + ex stages invalid leads to regfile_we_lsu being invalid too, which ensures
                          // that the regfile cannot be written anymore the tlm request is sent though; this flag is
                          // used in b_transport_data_cv32e40p to handle the "invalid" tlm request

                // Caution: this function contains sc_waits! It is implemented in cv32e40p_refinementmap.h as it is
                // highly architecture dependent Caution: this function wakes up the iss_cpu and sets the
                // iss_cpu_paused_on_interrupt_ flag
                if (sim_mode_ == SimulationMode::tandem)
                    flush_vrtl_pipeline_manually(clk_i_, &vrtl_core_.CSR.at(0x341), nullptr, &get_iss_cpu(),
                                                 iss_cpu_paused_on_interrupt_);
                else
                    flush_vrtl_pipeline_manually(clk_i_, &vrtl_core_.CSR.at(0x341), &vrtl_ref_core_.CSR.at(0x341),
                                                 &get_iss_cpu(), iss_cpu_paused_on_interrupt_);

                vrtl_mem_interaction_disabled_ = false;
            }

            wait(irq_i_[interrupt_id].negedge_event());

#if defined(DEBUG_EVENTS)
            fivp::util::logging::LOG_DEBUG(std::to_string(fivpcore_.get_time<fivp::cc_t>()),
                                           " ==================================== Interrupt cleared");
#endif
            pending_interrupt_ = false;
            (faulty_irq)[interrupt_id].write(false);
            (ref_irq)[interrupt_id].write(false);
        }
        (iss_irq)[interrupt_id].write(false);
    }
}

bool TransMuxer::iss_cpu_and_vrtl_cpu_aligned(fivp::CPUStructBase const *vrtl_core_struct) const
{
    if (auto vcs = dynamic_cast<VRTLCoreStruct const *>(vrtl_core_struct))
    {
        auto const &vrtl_core = *vcs;

        if (vrtl_core.IP.read() == read_corresponding_iss_reg<uint32_t>(vrtl_core.IP))
        {
            int gpr_deviating_reg_id = 0; // 0: all GPRs are equal, 0 < x < #regs: only one GPR deviates (x is id of
                                          // this register), -1: more than one GPR deviates

            for (auto &gpr : vrtl_core.GPR)
            {
                if (gpr.second.read() != read_corresponding_iss_reg<uint32_t>(gpr.second))
                {
                    if (gpr_deviating_reg_id != 0)
                    {
                        gpr_deviating_reg_id = -1; // more than one GPR deviates
                        break;
                    }

                    gpr_deviating_reg_id = gpr.first;
                }
            }

            if (gpr_deviating_reg_id == 0 ||
                (gpr_deviating_reg_id != -1 &&
                 (
                     /* fw from wb */ (
                         vrtl_core.wb_fw_we.read() && vrtl_core.wb_fw_addr_reg.read() == gpr_deviating_reg_id &&
                         vrtl_core.wb_fw_data_reg.read() ==
                             read_corresponding_iss_reg<uint32_t>(vrtl_core.GPR.at(gpr_deviating_reg_id))) ||
                     /* or fw from ex */ (
                         vrtl_core.alu_fw_we.read() && vrtl_core.alu_fw_addr_reg.read() == gpr_deviating_reg_id &&
                         vrtl_core.alu_fw_data_reg.read() ==
                             read_corresponding_iss_reg<uint32_t>(vrtl_core.GPR.at(gpr_deviating_reg_id))))))
            {
                return true;
            }
        }
    }
    else
    {
        XREPORT_FATAL("TransMuxer::iss_cpu_and_vrtl_cpu_aligned(VRTLCoreStruct "
                      "const *vrtl_core_struct) - "
                      "passed vrtl_core_struct is not a VRTLCoreStruct");
    }
    return false;
}
