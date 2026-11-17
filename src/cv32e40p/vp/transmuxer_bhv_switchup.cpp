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

#include "util/riscv_encoding.hpp"

MuxEvent_type TransMuxer::prepare_finish_iss(void)
{
// here we need to copy back from RTL to ISS
//************************Switch back to ISS*******************//

// Wait for the switch back to occur
// wait(start_switching_to_iss_sim_);
#if defined(DEBUG_EVENTS)
    fivp::util::logging::LOG_DEBUG(
        std::to_string(fivpcore_.get_time<fivp::cc_t>()),
        " ==================================== Switch back occured"); // wait until iss cpu is woken up after interrupt
#endif

    while (iss_cpu_paused_on_interrupt_ || pending_interrupt_)
        wait(clk_i_.negedge_event());

    // all incoming interrupts after this point must wait
    switch_status_ = SwitchStatus::switch_up_pending;

#if defined(DEBUG_EVENTS)
    fivp::util::logging::LOG_DEBUG(std::to_string(fivpcore_.get_time<fivp::cc_t>()),
                                   " ==================================== Switch back triggered");
#endif

    auto ip = RMap::create_register(
        fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.", PP_TO_STR(FIVP_RTL_TOP_NAME)),
        "id.pc");

    // Make sure that the Instruction Pointer in Decode Stage that we use to switch back to ETISS is legal, and that
    // decode stage is valid and currently decoding, i.e. not stalled. Otherwise we could switch back with a stale IP in
    // decode stage if its predecessor is a branch taken or jump
    auto temp_ip = ip.read(); // vrtl_core_.IP.read();
#if !defined(DEBUG_EVENTS)
    fivp::util::logging::LOG_OBLIGAT("<entry> switch-back IP[", TO_HEXSTR_32(temp_ip), "]");
#endif
    bool is_illegal, is_decoding, id_valid, halt_id, ex_ready, ex_valid, lsu_busy, lsu_we_ex, wb_valid;
    uint32_t switch_back_ip = 0;
#if defined(MICRO_ALIGN)
    while (true)
    {
        lsu_we_ex = vrtl_core_.lsu_we_ex.read();
        wb_valid = vrtl_core_.wb_valid.read();
        lsu_busy = vrtl_core_.lsu_busy.read();
        ex_ready = vrtl_core_.ex_ready.read();
        ex_valid = vrtl_core_.ex_valid.read();
        halt_id = vrtl_core_.halt_id.read();
        id_valid = vrtl_core_.id_valid.read();
        is_decoding = vrtl_core_.is_decoding.read();
        is_illegal = vrtl_core_.is_illegal.read();
        temp_ip = ip.read(); // vrtl_core_.IP.read();

        if (!id_valid || !is_decoding || is_illegal ||
            halt_id
            //|| !ex_valid // there is still a multicycle operation inside the EX stage
            || (lsu_busy && !lsu_we_ex
                //&& !wb_valid
                ) // LSU still busy with loading. Not yet able to commit through writeback
        )
        {
            wait(clk_i_.negedge_event());
        }
        else
        {
            break;
        }
    }
    switch_back_ip = temp_ip;
#else // defined(MICRO_ALIGN)

    int timeout_cycles = 50;
    int count_stalls = 25;
    int count_nops =
        10; // TODO: leave at the first encountered nop? -> does not guarantee commit of predecessor instructions
    while (count_nops)
    {
        is_decoding = vrtl_core_.is_decoding.read();
        is_illegal = vrtl_core_.is_illegal.read();
        temp_ip = vrtl_core_.IP.read();

        // #if defined(DEBUG) && defined(DEBUG_EVENTS)
        bool nopified = false;
        // #endif
        if (!is_decoding || is_illegal)
        {
            if (is_illegal)
            {
                // check whether it is one of our CNOPs that have cause a corrupted half of a 32-bit misaligned
                // instruction we do this by simply checking wether the current address of the decode stage is one of
                // our NOPs: the upper half of the illegal instruction must be contained in our nop set.
                // auto illegal_pc = static_cast<uint32_t>(sv_read_PC());

                auto nop_found = std::find_if(nopified_iif_addrs_.begin(), nopified_iif_addrs_.end(),
                                              [temp_ip](auto const &nopaddr) { return nopaddr == temp_ip + 2; });
                if (nop_found != nopified_iif_addrs_.end())
                {
                    --count_nops;
                    if (switch_back_ip == 0)
                        switch_back_ip = temp_ip;
                }
            }
        }
        else
        {
            auto nop_found = std::find(nopified_iif_addrs_.begin(), nopified_iif_addrs_.end(), temp_ip);
            if (nop_found != nopified_iif_addrs_.end())
            {
                nopified = true;
                --count_nops;
                if (switch_back_ip == 0)
                    switch_back_ip = temp_ip;
            }
            encountered_id_addrs_.push_front(temp_ip);
        }
        fivp::util::logging::LOG_DEBUG(std::to_string(fivpcore_.get_time<fivp::cc_t>()), "\t| ",
                                       TO_HEXSTR_0x32(temp_ip), nopified ? "\t|NOP" : "");

        advance_simulation();
        auto check_runtime = fivpcore_.check_runtime_exit();
        if (check_runtime != +RuntimeExitManager_type::CONTINUE)
        {
            fivp::util::logging::LOG_INFO("Switch-up encountered timeout during alignment.");
            return MuxEvent_type::PREPARE_SWITCHUP_PIPELINESTALLED;
        }
        if (--timeout_cycles <= 0)
        {
            return MuxEvent_type::PREPARE_SWITCHUP_TIMEOUT_ERROR;
        }
    }

#endif // defined(MICRO_ALIGN)

    // start switch back
    switch_status_ = SwitchStatus::switching_up;

#if defined(DEBUG_EVENTS)
    fivp::util::logging::LOG_DEBUG(std::to_string(fivpcore_.get_time<fivp::cc_t>()),
                                   " ==================================== Switch back started");
#endif
    // copy GPRs and CSRs from vrtl_core to iss
    for (auto &gpr : vrtl_core_.GPR)
    {
        write_corresponding_iss_reg(gpr.second, gpr.second.read());
        // Making sure that if the value of a GPR is in a forward path the forwarded value is copied
        if (gpr.first == vrtl_core_.wb_fw_addr_reg.read() && vrtl_core_.wb_fw_we.read())
        {
            write_corresponding_iss_reg(gpr.second, vrtl_core_.wb_fw_data_reg.read());
        }
        if (gpr.first == vrtl_core_.alu_fw_addr_reg.read() && vrtl_core_.alu_fw_we.read())
        {
            write_corresponding_iss_reg(gpr.second, vrtl_core_.alu_fw_data_reg.read());
        }
    }

    ///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // MSTATUS 768 0x300
    auto _vCSR_MSTATUS = vrtl_core_.CSR.at(CSR_MSTATUS).read();
    write_corresponding_iss_reg(vrtl_core_.CSR.at(CSR_MSTATUS), _vCSR_MSTATUS & 0x21899);
    ///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // MISA 769 0x301
    auto _vCSR_MISA = vrtl_core_.CSR.at(CSR_MISA).read();
    write_corresponding_iss_reg(vrtl_core_.CSR.at(CSR_MISA), _vCSR_MISA);
    ///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // MEDELEG 770 0x302
    ///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // MIDELEG 771 0x303
    ///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // MIE 772 0x304
    auto _vCSR_MIE = vrtl_core_.CSR.at(CSR_MIE).read();
    write_corresponding_iss_reg(vrtl_core_.CSR.at(CSR_MIE), _vCSR_MIE & 0xFFF);
    ///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // MTVEC 773 0x305
    auto _vCSR_MTVEC = vrtl_core_.CSR.at(CSR_MTVEC).read();
    write_corresponding_iss_reg(vrtl_core_.CSR.at(CSR_MTVEC),
                                _vCSR_MTVEC
#ifdef LEGACY
                                    << 8
#endif
    ); // _vCSR_MTVEC << 8); shift was needed in earlier version of switch up were we used the traced
       // signals instead of the DPI CSR read functions to get RTL ISA register values
    ///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // MCOUNTEREN 774 0x306
    // auto _vCSR_MCOUNTEREN = vrtl_core_.CSR.at(CSR_MCOUNTEREN).read();
    // write_corresponding_iss_reg(vrtl_core_.CSR.at(CSR_MCOUNTEREN), _vCSR_MCOUNTEREN);
    ///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // MSCRATCH 832 0x340
    auto _vCSR_MSCRATCH = vrtl_core_.CSR.at(CSR_MSCRATCH).read();
    write_corresponding_iss_reg(vrtl_core_.CSR.at(CSR_MSCRATCH), _vCSR_MSCRATCH);
    ///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // MEPC
    auto _vCSR_MEPC = vrtl_core_.CSR.at(CSR_MEPC).read();
    write_corresponding_iss_reg(vrtl_core_.CSR.at(CSR_MEPC), _vCSR_MEPC);
    ///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // MCAUSE
    auto _vCSR_MCAUSE = vrtl_core_.CSR.at(CSR_MCAUSE).read();
    write_corresponding_iss_reg(vrtl_core_.CSR.at(CSR_MCAUSE), _vCSR_MCAUSE & 0x8000001F);
    ///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // MTVAL
    auto _vCSR_MTVAL = vrtl_core_.CSR.at(CSR_MTVAL).read();
    write_corresponding_iss_reg(vrtl_core_.CSR.at(CSR_MTVAL), _vCSR_MTVAL);
    ///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // MIP
    auto _vCSR_MIP = vrtl_core_.CSR.at(CSR_MIP).read();
    write_corresponding_iss_reg(vrtl_core_.CSR.at(CSR_MIP), _vCSR_MIP);

    // std::cout << std::dec << fivpcore_.get_time<fivp::cc_t>() << "ETISS.CSR() - after: " <<
    // read_corresponding_iss_reg<uint32_t>(vrtl_core_.CSR.at(CSR_MIP)) << std::endl;

    // Check the ips before

    // std::cout << std::dec << fivpcore_.get_time<fivp::cc_t>()
    //               << " vrlt(IP)" << vrtl_core_.IP.read() << std::endl;
    // std::cout << std::dec << fivpcore_.get_time<fivp::cc_t>()
    //               << " vrlt_ref(IP)" << vrtl_ref_core_.IP.read() << std::endl;
    // std::cout << std::dec << fivpcore_.get_time<fivp::cc_t>()
    //              << " etiss(IP)" << read_corresponding_etiss_reg(vrtl_core_.IP) << std::endl;
    // std::cout << std::dec << fivpcore_.get_time<fivp::cc_t>()
    //               << " etiss_ref(IP)" << read_corresponding_etiss_reg(vrtl_ref_core_.IP) << std::endl;

    // copy the IP from vrtl_core to iss

    write_corresponding_iss_reg(vrtl_core_.IP, switch_back_ip); // temp_ip);
    fivp::util::logging::LOG_OBLIGAT("<exit> switch-back IP[", TO_HEXSTR_32(switch_back_ip), "]");
    /*std::cout << std::dec << fivpcore_.get_time<fivp::cc_t>()
                  << " vrlt(IP)" << vrtl_core_.IP.read() << std::endl;
    std::cout << std::dec << fivpcore_.get_time<fivp::cc_t>()
                  << " vrlt_ref(IP)" << vrtl_ref_core_.IP.read() << std::endl;
    std::cout << std::dec << fivpcore_.get_time<fivp::cc_t>()
                  << " etiss(IP)" << read_corresponding_iss_reg<uint32_t>(vrtl_core_.IP) << std::endl;
    std::cout << std::dec << fivpcore_.get_time<fivp::cc_t>()
                  << " etiss_ref(IP)" << read_corresponding_iss_reg<uint32_t>(vrtl_ref_core_.IP) << std::endl;

    */
    // fault_active = false;

#if defined(DEBUG_EVENTS)
    fivp::util::logging::LOG_DEBUG(std::to_string(fivpcore_.get_time<fivp::cc_t>()),
                                   " ==================================== Switch back executed");
#endif
#if defined(DEBUG_EVENTS)
    fivp::util::logging::LOG_DEBUG(std::to_string(fivpcore_.get_time<fivp::cc_t>()),
                                   " ==================================== Switch back finished");
#endif
    switch_status_ = SwitchStatus::converge_iss;

    /* force update ISS local time to avoid negative overflows in generation*/
    // auto &iss_cpu = get_iss_cpu();
    // iss_cpu.etiss_core_->getState()->cpuTime_ps = fivpcore_.get_time<sc_core::sc_time>().to_seconds() * 1e12;
    get_iss_cpu().align_cpu_to_systemc_time(); // updateCPUTime(iss_cpu.etiss_core_->getState(), sc_core::SC_ZERO_TIME);

    return MuxEvent_type::PREPARE_SWITCHUP_OK;
}
