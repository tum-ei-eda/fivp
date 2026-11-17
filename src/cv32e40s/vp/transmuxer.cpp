// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cv32e40s/vp/transmuxer.cpp
/// @date 2023-11-20
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "vp/transmuxer.h"
#include "fivpcore.hpp"
#include "multilevel/fault_injector.hpp"

#include "multilevel/mut_struct_impl.hpp"
#include "multilevel/mut_bhv_impl.hpp"
#include "multilevel/cpu_mux_behavior.hpp"
#include "multilevel/payload.hpp"

#include "vp/rtlcpu.h"

#include <iomanip>
#include <cassert>
#include <string>
#include <stdexcept>
#include <algorithm>
#include <filesystem>
#include "util/private_mem.hpp"

#include "Vcv32e40s_vrtlmodapi.hpp"
#include "Vcv32e40s_vrtlmod_diffapi.hpp"

// #define DEF_ALWAYS_WRITE_MRO
//  #define SNAP_DIFFS

// #define DEBUG_GP true
// #define DEBUG_EVENTS true

#include "multilevel/switch_system.hpp"

#include "util/logging.hpp"

namespace
{
// Verilator 5 can flatten hardened CSR readback into its primary flip-flops.
// Masks and reset values follow cv32e40s_pkg.sv / cv32e40s_cs_registers.sv
// for the wrapper's basic-interrupt configuration. Shadow registers stay microarchitectural.
std::list<std::string> resolve_isa_registers(std::list<std::string> const &names,
                                             std::map<std::string, vrtlfi::td::TDentry *> const &targets)
{
    struct SplitCsr
    {
        char const *module;
        uint32_t mask;
        uint32_t reset;
    };
    static constexpr SplitCsr split_csrs[]{
        { "mstatus_csr_i", 0x00221888U, 0x00001800U },
        { "mepc_csr_i", 0xfffffffeU, 0U },
        { "mscratch_csr_i", 0xffffffffU, 0U },
        { "basic_mode_csrs__DOT__mtvec_csr_i", 0xffffff81U, 1U },
        { "basic_mode_csrs__DOT__mie_csr_i", 0xffff0888U, 0U },
    };
    std::list<std::string> resolved;
    for (auto const &name : names)
    {
        if (targets.count(name))
        {
            resolved.push_back(name);
            continue;
        }
        bool found = false;
        for (auto const &csr : split_csrs)
        {
            auto suffix = std::string("__DOT__") + csr.module + "__DOT__rdata_q";
            if (name.size() < suffix.size() || name.compare(name.size() - suffix.size(), suffix.size(), suffix))
                continue;
            auto prefix = name.substr(0, name.size() - std::string("rdata_q").size());
            for (unsigned bit = 0; bit < 32; ++bit)
            {
                if (!(csr.mask & (uint32_t{ 1 } << bit)))
                    continue;
                bool reset = csr.reset & (uint32_t{ 1 } << bit);
                auto physical = prefix + "gen_hardened__DOT__gen_csr__BRA__" + std::to_string(bit) +
                                "__KET____DOT__gen_unmasked__DOT__gen_rv" + (reset ? "1" : "0") + "__DOT__" +
                                (reset ? "sffs" : "sffr") + "_rdatareg__DOT__q_o";
                auto target = targets.find(physical);
                if (target == targets.end() || !target->second || target->second->bits_ != 1)
                    throw std::runtime_error("Missing CV32E40S architectural CSR bit: " + physical);
                resolved.push_back(physical);
            }
            found = true;
            break;
        }
        if (!found)
            throw std::runtime_error("Missing CV32E40S architectural target: " + name);
    }
    return resolved;
}
} // namespace

TransMuxer::TransMuxer(sc_module_name const name, etiss_sc::CPUParams &&cpu_params, fivp::FIVPCore const &fivpcore)
    : fivp::CpuMultiplexerBehavior(fivpcore)
    , fivp::CpuMultiplexerStructure</*TLM_PARENT_T*/ TransMuxer, /*N_CPU*/ 3, N_IRQ_LINES>(name, std::move(cpu_params))
    , vrtl_core_{ RMap::create_IP_map(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                         PP_TO_STR(FIVP_RTL_TOP_NAME))),
                  RMap::create_GPR_map(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                          PP_TO_STR(FIVP_RTL_TOP_NAME))),
                  RMap::create_CSR_map(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                          PP_TO_STR(FIVP_RTL_TOP_NAME))),
                  RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                         PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                      "id.valid"),
                  RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                         PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                      "id.halt_id"),
                  RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                         PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                      "id.is_decoding"),
                  RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                         PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                      "id.is_illegal"),
                  RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                         PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                      "ex.ready"),
                  RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                         PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                      "ex.valid"),
                  RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                         PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                      "lsu.busy"),
                  RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                         PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                      "lsu.we_ex"),
                  RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                         PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                      "wb.we"),
                  RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                         PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                      "wb.valid"),
                  RMap::create_register(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                           PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                        "wb.addr"),
                  RMap::create_register(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                           PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                        "wb.data"),
                  RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                         PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                      "alu.fw.we"),
                  RMap::create_register(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                           PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                        "alu.fw.addr"),
                  RMap::create_register(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.",
                                                           PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                        "alu.fw.data") }
    , vrtl_ref_core_{ RMap::create_IP_map(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                             PP_TO_STR(FIVP_RTL_TOP_NAME))),
                      RMap::create_GPR_map(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                              PP_TO_STR(FIVP_RTL_TOP_NAME))),
                      RMap::create_CSR_map(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                              PP_TO_STR(FIVP_RTL_TOP_NAME))),
                      RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                             PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                          "id.valid"),
                      RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                             PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                          "id.halt_id"),
                      RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                             PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                          "id.is_decoding"),
                      RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                             PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                          "id.is_illegal"),
                      RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                             PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                          "ex.ready"),
                      RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                             PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                          "ex.valid"),
                      RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                             PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                          "lsu.busy"),
                      RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                             PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                          "lsu.we_ex"),
                      RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                             PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                          "wb.we"),
                      RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                             PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                          "wb.valid"),
                      RMap::create_register(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                               PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                            "wb.addr"),
                      RMap::create_register(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                               PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                            "wb.data"),
                      RMap::create_signal(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                             PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                          "alu.fw.we"),
                      RMap::create_register(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                               PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                            "alu.fw.addr"),
                      RMap::create_register(fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                                               PP_TO_STR(FIVP_RTL_TOP_NAME)),
                                            "alu.fw.data") }

{
    SC_METHOD(forward_clk);
    sensitive << clk_i_;
    dont_initialize();

    SC_METHOD(forward_rst);
    sensitive << rst_i_;
    dont_initialize();

    RTLCPU const *faulty_cpu =
        /*CpuMultiplexerStructure<>::*/ add_cpu<RTLCPU, fivp::mux_rtlcpu_ports_t<N_IRQ_LINES, N_BOOT_ADDR_BITS>>(
            FAULTY_RTL_CPU_NAME, etiss_sc::make_cpu_params_struct(cpu_params_, FAULTY_RTL_CPU_NAME), fivpcore);

    RTLCPU const *refRTL_cpu =
        /*CpuMultiplexerStructure<>::*/ add_cpu<RTLCPU, fivp::mux_rtlcpu_ports_t<N_IRQ_LINES, N_BOOT_ADDR_BITS>>(
            REFERENCE_RTL_CPU_NAME, etiss_sc::make_cpu_params_struct(cpu_params_, REFERENCE_RTL_CPU_NAME), fivpcore);

    if (true || fivpcore_.frontend().get_converge_mode() == +Converge_type::TEST_SWITCHUP ||
        fivpcore_.frontend().get_boot_mode() ==
            +Boot_type::FAST_FORWARD_ISS) // we still add all ISS cores although we might not converge with it or fast
    // forward. In CHECKPOINT we simply set ETISS on entry to sleep
    {
        auto const *iss_cpu =
            /*CpuMultiplexerStructure<>::*/ add_cpu<ISSCPU, fivp::mux_cpu_ports_t<N_IRQ_LINES>>(
                ISS_CPU_NAME, etiss_sc::make_cpu_params_struct(cpu_params_, ISS_CPU_NAME), fivpcore);
    }
    if (fivpcore_.frontend().get_boot_mode() == +Boot_type::NONE)
    {
        if (fivpcore_.frontend().get_converge_mode() != +Converge_type::NONE)
            SC_REPORT_FATAL(this->name(), "Direct RTL boot requires convergence NONE; use existing checkpoint/ISS boot "
                                          "for accelerated convergence");
        switch_status_ = SwitchStatus::test_active;
        SC_THREAD(start_direct_rtl);
    }

    last_rtl_instr_gp_.set_data_ptr(last_rtl_instr_gp_data_);
    last_rtl_data_gp_.set_data_ptr(last_rtl_data_gp_data_);
    last_rtl_instr_gp_.set_byte_enable_ptr(last_rtl_instr_gp_byteen_);
    last_rtl_data_gp_.set_byte_enable_ptr(last_rtl_data_gp_byteen_);
}

std::vector<std::pair<std::string, uint64_t>> TransMuxer::get_cpus_program_counters(void) const
{
    std::vector<std::pair<std::string, uint64_t>> rarr{
        std::pair<std::string, uint64_t>{ FAULTY_RTL_CPU_NAME, vrtl_core_.IP.read() },
        std::pair<std::string, uint64_t>{ REFERENCE_RTL_CPU_NAME, vrtl_ref_core_.IP.read() },
        std::pair<std::string, uint64_t>{ ISS_CPU_NAME, read_corresponding_iss_reg<uint32_t>(vrtl_core_.IP) },
    };

    return rarr;
}

void TransMuxer::setupDMI(uint64_t addr)
{
    dmi_objects_.push_front(tlm::tlm_dmi());

    tlm::tlm_generic_payload payload{};
    payload.set_command(tlm::TLM_READ_COMMAND);
    payload.set_address(addr);
    payload.set_data_ptr(nullptr);
    payload.set_data_length(0);
    payload.set_streaming_width(0);
    payload.set_byte_enable_ptr(nullptr);
    payload.set_dmi_allowed(false);
    payload.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

    if (!((*data_sock_i_)->get_direct_mem_ptr(payload, dmi_objects_.front()) && dmi_objects_.front().get_dmi_ptr()))
    {
        dmi_objects_.pop_front();
        XREPORT_FATAL("DMI not successful in CPU::setupDMI()");
    }

    // give the gp storage some buffer
    last_rtl_instr_gp_.set_data_ptr(last_rtl_instr_gp_data_);
    last_rtl_data_gp_.set_data_ptr(last_rtl_data_gp_data_);
    last_rtl_instr_gp_.set_byte_enable_ptr(last_rtl_instr_gp_byteen_);
    last_rtl_data_gp_.set_byte_enable_ptr(last_rtl_data_gp_byteen_);

    // also directly for ISS_CPU:
    /*
    if (true || fivpcore_.frontend().get_converge_mode() == +Converge_type::TEST_SWITCHUP ||
        fivpcore_.frontend().get_boot_mode() ==
            +Boot_type::FAST_FORWARD_ISS) // we still add all ISS cores although we might not converge with it or fast
                                          // forward. In CHECKPOINT we simply set ETISS on entry to sleep
    {
        cpus_.at(ISS_CPU_NAME)->setupDMI(addr);
    }
    */
}

bool TransMuxer::get_direct_mem_ptr_instr(tlm::tlm_generic_payload &gp, tlm::tlm_dmi &dmi_data)
{
    return (*instr_sock_i_)->get_direct_mem_ptr(gp, dmi_data);
}
bool TransMuxer::get_direct_mem_ptr_data(tlm::tlm_generic_payload &gp, tlm::tlm_dmi &dmi_data)
{
    return (*data_sock_i_)->get_direct_mem_ptr(gp, dmi_data);
}

void TransMuxer::setup(void)
{
    fivp::CpuMultiplexerStructure</*TLM_PARENT_T*/ TransMuxer, /*N_CPU*/ 3,
                                  N_IRQ_LINES>::setup<VRTLMODAPI, VRTLMODAPI_DIFF>(get_faultyRTL_cpu().rtl_, fivpcore_,
                                                                                   *this, get_referenceRTL_cpu().rtl_);

    cpus_sockets_.at(FAULTY_RTL_CPU_NAME)
        ->instr_sock_t_.register_b_transport(this, &TransMuxer::b_transport_instr_faulty);
    cpus_sockets_.at(FAULTY_RTL_CPU_NAME)
        ->instr_sock_t_.register_transport_dbg(this, &TransMuxer::transport_dbg_instr_faulty);
    cpus_sockets_.at(FAULTY_RTL_CPU_NAME)
        ->data_sock_t_.register_b_transport(this, &TransMuxer::b_transport_data_faulty);
    cpus_sockets_.at(FAULTY_RTL_CPU_NAME)
        ->data_sock_t_.register_transport_dbg(this, &TransMuxer::transport_dbg_data_faulty);

    cpus_sockets_.at(REFERENCE_RTL_CPU_NAME)
        ->instr_sock_t_.register_b_transport(this, &TransMuxer::b_transport_instr_reference);
    cpus_sockets_.at(REFERENCE_RTL_CPU_NAME)
        ->instr_sock_t_.register_transport_dbg(this, &TransMuxer::transport_dbg_instr_reference);
    cpus_sockets_.at(REFERENCE_RTL_CPU_NAME)
        ->data_sock_t_.register_b_transport(this, &TransMuxer::b_transport_data_reference);
    cpus_sockets_.at(REFERENCE_RTL_CPU_NAME)
        ->data_sock_t_.register_transport_dbg(this, &TransMuxer::transport_dbg_data_reference);

    if (true || fivpcore_.frontend().get_converge_mode() == +Converge_type::TEST_SWITCHUP ||
        fivpcore_.frontend().get_boot_mode() ==
            +Boot_type::FAST_FORWARD_ISS) // we still add all ISS cores although we might not converge with it or fast
                                          // forward. In CHECKPOINT we simply set ETISS on entry to sleep
    {
        cpus_sockets_.at(ISS_CPU_NAME)->instr_sock_t_.register_b_transport(this, &TransMuxer::b_transport_instr_iss);
        cpus_sockets_.at(ISS_CPU_NAME)
            ->instr_sock_t_.register_transport_dbg(this, &TransMuxer::transport_dbg_instr_iss);
        cpus_sockets_.at(ISS_CPU_NAME)
            ->instr_sock_t_.register_get_direct_mem_ptr(this, &TransMuxer::get_direct_mem_ptr_instr);
        cpus_sockets_.at(ISS_CPU_NAME)->data_sock_t_.register_b_transport(this, &TransMuxer::b_transport_data_iss);
        cpus_sockets_.at(ISS_CPU_NAME)->data_sock_t_.register_transport_dbg(this, &TransMuxer::transport_dbg_data_iss);
        cpus_sockets_.at(ISS_CPU_NAME)
            ->data_sock_t_.register_get_direct_mem_ptr(this, &TransMuxer::get_direct_mem_ptr_data);
    }

    isa_regs_ = resolve_isa_registers(isa_regs_, get_faultyRTL_cpu().rtl_->td_);
    for (const auto &reg_name : isa_regs_)
    {
        vrtlfi::td::TDentry const *t = get_faultyRTL_cpu().rtl_->td_.at(reg_name);
        MACRO_regs_map_[get_faultyRTL_cpu().rtl_->target2id_.at(t)] = reg_name;
    }
}

void TransMuxer::forward_clk()
{
    // TODO: optimize this block, statics might not be a good idea >>>>
    static auto &faulty_clk = get_faulty_signals().clk_;
    static auto &ref_clk = get_reference_signals().clk_;
    // static auto &iss_clk = get_iss_signals().clk_; // there is no iss_clk in that sense.
    // <<<
    switch (switch_status_)
    {
    case SwitchStatus::fast_forward_checkpoint:
        [[fallthrough]];
    case SwitchStatus::fast_forward_iss:
    {
        // iss_clk = clk_i_; // no need to forward a clock to iss
        break;
    }
    case SwitchStatus::switch_down_pending:
    {
        // iss_clk = clk_i_; // no need to forward a clock to iss
        break;
    }
    case SwitchStatus::switching_down:
    {
        faulty_clk = clk_i_;
        ref_clk = clk_i_;
        break;
    }
    case SwitchStatus::rtl_ref_active:
        [[fallthrough]];
    case SwitchStatus::test_active:
    {
        faulty_clk = clk_i_;
        ref_clk = clk_i_;
        break;
    }
    case SwitchStatus::switch_up_pending:
        [[fallthrough]];
    case SwitchStatus::switching_up:
        faulty_clk = clk_i_;
        break;
    case SwitchStatus::converge_iss:
    {
        // iss_clk = clk_i_; // no need to forward a clock to iss
        break;
    }
    case SwitchStatus::converge_rtl:
    {
        faulty_clk = clk_i_;
        break;
    }
    }
}

void TransMuxer::forward_rst()
{
    // TODO: optimize this block, statics might not be a good idea >>>>
    static auto &faulty_rst = get_faulty_signals().rst_;
    static auto &ref_rst = get_reference_signals().rst_;
    static auto &iss_rst = get_iss_signals().rst_;
    // <<<
    // just forward everything.
    iss_rst = rst_i_;
    faulty_rst = rst_i_;
    ref_rst = rst_i_;
}

/************************************************************************
 * Logging                                                              *
 ************************************************************************/
void TransMuxer::log_core_flags(fivp::CPUStructBase const *vrtl_core_struct) const
{
    if (auto vcs = dynamic_cast<VRTLCoreStruct const *>(vrtl_core_struct))
    {
        auto const &vrtl_core = *vcs;
        bool equal = true;
        for (auto &gpr : vrtl_core.GPR)
        {
            if (gpr.second.read() != read_corresponding_iss_reg<uint32_t>(gpr.second))
            {
                equal = false;
                break;
            }
        }
        std::stringstream ss;
        ss << (equal ? "true" : "false") << " <- GPRs identical "
           << ", id.valid: " << (vrtl_core.id_valid.read() ? "1" : "0")
           << ", ex.ready: " << (vrtl_core.ex_ready.read() ? "1" : "0") << ", wb.addr: " << std::hex
           << (vrtl_core.wb_fw_addr_reg.read()) << ", wb.data: " << std::hex << (vrtl_core.wb_fw_data_reg.read())
           << ", wb.we: " << (vrtl_core.wb_fw_we.read() ? "1" : "0") << ", alu.fw.addr: " << std::hex
           << (vrtl_core.alu_fw_addr_reg.read()) << ", alu.fw.data: " << std::hex << (vrtl_core.alu_fw_data_reg.read())
           << ", alu.fw.we: " << (vrtl_core.alu_fw_we.read() ? "1" : "0") << std::endl;
        fivp::util::logging::LOG_INFO(ss.str());
    }
    else
    {
        fivp::util::logging::LOG_FATAL("TransMuxer::log_core_flags(VRTLCoreStruct const "
                                       "*vrtl_core_struct) - passed CPUStruct is not a Cv32e40pVRTLCoreStruct");
    }
}

/************************************************************************
 * blocking transport functions                                     *
 ************************************************************************/
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// Faulty-RTL-CPU Transport Functions /////////////////////////////////////////////////////////////////////////////////
void TransMuxer::b_transport_instr_faulty(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay)
{
    if (gp.is_dmi_allowed())
        XREPORT_FATAL("DMI is currently not supported data transactions in RTL CPUs");

    switch (switch_status_)
    {
    case SwitchStatus::switch_up_pending:
    {
#if defined(DEBUG)
        // console_log(gp, "vrtl  instr (NOPIFY) ---");
        console_log(gp, "vrtl  instr (LOAD INSTR NOPIFY) ---");
#endif
        (*instr_sock_i_)->b_transport(gp, delay);
#if !defined(MICRO_ALIGN)
        /*TODO: if we overwrite all instruction bus transactions with NOPs there is a likeliness of overwriting a second
         * half (bytes 2+3) of a 4 word ([3,2,1,0]) instruction that was fetched before we entered the switch back*/
        const uint16_t cnop_code = 0b0000000000000001;
        auto addr = gp.get_address();
        auto data_len = gp.get_data_length();
        auto data_ptr = gp.get_data_ptr();
        for (int i = 0; i < data_len; i += sizeof(uint16_t))
        {
            std::memcpy(&(data_ptr[i]), (void *)&cnop_code, sizeof(uint16_t));
            nopified_iif_addrs_.emplace_back(addr + i);
        }
#endif
#if defined(DEBUG) && defined(DEBUG_GP)
        log_gp(gp);
#endif
    }
    break;
    case SwitchStatus::rtl_ref_active:
        [[fallthrough]];
    case SwitchStatus::converge_rtl:
    {
        (*instr_sock_i_)->b_transport(gp, delay);
#if defined(DEBUG_GP)
        console_log(gp, "vrtl  instr  ---");
        log_gp(gp);
#endif
    }
    break;
    case SwitchStatus::switching_down:
        [[fallthrough]];
    case SwitchStatus::test_active:
    {
#if defined(DEBUG_GP)
        console_log(gp, ">entry> faulty instr ---");
#endif
        // last_rtl_instr_gp_ = gp;
        auto addr = gp.get_address();
        (*instr_sock_i_)->b_transport(gp, delay);
        if (systeminterface_faulty_and_reference_aligned_)
        {
            last_rtl_instr_gp_.deep_copy_from(gp);
            last_rtl_instr_gp_.set_address(addr);
            // do we really need to do a deep copy, after all we just want to
            // check addr, alignment, byte enable etc. ...
            faultyRTL_instr_tlm_finished_.notify(
                sc_core::SC_ZERO_TIME); // notify the most-likely currently waiting reference RTL, what happens if it is
                                        // not already waiting? sc_event is not mutex
#if defined(DEBUG_GP)
            console_log(last_rtl_instr_gp_, "!notify-wait! faulty instr ---");
#endif
            // iwait_ = true;
            // sc_core::wait(
            //     referenceRTL_instr_tlm_finished_); // wait for the reference to process the alignment check, TODO:
            //                                        // place time-out here to handle possible hang scenes?
            sc_core::wait(clk_i_.negedge_event() | referenceRTL_instr_tlm_finished_);
            if (__UNLIKELY(!referenceRTL_instr_tlm_finished_.triggered()))
            {
                // we received the negative clock edge event before an answer from reference core. This means we are
                // misaligned w.r.t. transaction sequencing.
                systeminterface_faulty_and_reference_aligned_ = false;
            }
            else
            {
                // we've got a alignment signal from the reference core within this transaction evaluation cycle
                // return false;
            }
            // iwait_ = false;
        }
#if defined(DEBUG_GP)
        console_log(last_rtl_instr_gp_, "<exit< faulty instr ---");
#endif
    }
    break;
    case SwitchStatus::fast_forward_checkpoint:
        [[fallthrough]];
    case SwitchStatus::switching_up:
        [[fallthrough]]; // faulty core should not be active here!
    default:
        XREPORT_FATAL("Should be frozen ISS invoked TransMuxer::b_transport_instr_faulty()!");
    }
}

unsigned TransMuxer::transport_dbg_instr_faulty(tlm::tlm_generic_payload &gp)
{
#if defined(DEBUG_GP)
    console_log(gp, "vrtl  instr dbg");
#endif
    // if(!fivpcore_.frontend().get_reference_run_active()) // ok in reference
    XREPORT_WARNING("TransMuxer::transport_dbg_instr_faulty: Debug transports "
                    "should not be used by the RTL cores!");
    return (*instr_sock_i_)->transport_dbg(gp);
}

void TransMuxer::b_transport_data_faulty(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay)
{
    if (gp.is_dmi_allowed())
        XREPORT_FATAL("DMI is currently not supported data transactions in RTL CPUs");

    switch (switch_status_)
    {
    case SwitchStatus::rtl_ref_active:
        [[fallthrough]];
    case SwitchStatus::switch_up_pending:
        [[fallthrough]];
    case SwitchStatus::converge_rtl:
    {
        (*data_sock_i_)->b_transport(gp, delay);
#if defined(DEBUG_GP)
        console_log(gp, "vrtl  data  ---");
        log_gp(gp);
#endif
    }
    break;
    case SwitchStatus::switching_down:
        [[fallthrough]];
    case SwitchStatus::test_active:
    {
#if defined(DEBUG_GP)
        console_log(gp, ">entry> faulty data ---");
#endif
        // last_rtl_data_gp_ = gp;

        auto addr = gp.get_address();
        (*data_sock_i_)->b_transport(gp, delay);

        if (systeminterface_faulty_and_reference_aligned_)
        {
            last_rtl_data_gp_.deep_copy_from(gp);
            last_rtl_data_gp_.set_address(addr); // restore addr, could possibly be altered by router
            // do we really need to do a deep copy, after all we just want to
            // check addr, alignment, byte enable etc. ...
            faultyRTL_data_tlm_finished_.notify(
                sc_core::SC_ZERO_TIME); // notify the most-likely currently waiting reference RTL
#if defined(DEBUG_GP)
            console_log(last_rtl_data_gp_, "!notify-wait! faulty data ---");
#endif
            // dwait_ = true;
            //  sc_core::wait(referenceRTL_data_tlm_finished_); // wait for the reference to process the alignment
            //  check,
            //                                                  // TODO: place time-out here to handle possible hang
            //                                                  scenes?
            sc_core::wait(clk_i_.negedge_event() | referenceRTL_data_tlm_finished_);
            if (__UNLIKELY(!referenceRTL_data_tlm_finished_.triggered()))
            {
                // we received the negative clock edge event before an answer from reference core. This means we are
                // misaligned w.r.t. transaction sequencing.
                systeminterface_faulty_and_reference_aligned_ = false;
            }
            else
            {
                // we've got a alignment signal from the reference core within this transaction evaluation cycle
                // return false;
            }
            // dwait_ = false;
        }
#if defined(DEBUG_GP)
        console_log(last_rtl_data_gp_, "<exit< faulty data ---");
#endif

        // now we should compare the two payloads

        // in case they are different remember this (we need to converge! possibly with ISS but we need to finish the
        // simulation!)
    }
    break;
    case SwitchStatus::fast_forward_checkpoint:
        [[fallthrough]];
    case SwitchStatus::switching_up:
        [[fallthrough]]; // faulty core should not be active here!
    default:
        XREPORT_FATAL("Should be frozen ISS invoked TransMuxer::b_transport_data_iss()!");
    }
}

unsigned TransMuxer::transport_dbg_data_faulty(tlm::tlm_generic_payload &gp)
{
#if defined(DEBUG_GP)
    console_log(gp, "vrtl  data  dbg");
#endif
    // if(!fivpcore_.frontend().get_reference_run_active()) // ok in reference
    XREPORT_WARNING("TransMuxer::transport_dbg_data_faulty: Debug transports "
                    "should not be used by the RTL cores!");
    return (*data_sock_i_)->transport_dbg(gp);
}
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// Reference-RTL-CPU Transport Functions //////////////////////////////////////////////////////////////////////////////
void TransMuxer::b_transport_instr_reference(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay)
{
    switch (switch_status_)
    {
    case SwitchStatus::rtl_ref_active:
    {
        (*instr_sock_i_)->b_transport(gp, delay);
        // transport_dbg_instr_faulty(gp);
        break;
    }
    case SwitchStatus::switching_down:
        [[fallthrough]];
    case SwitchStatus::test_active:
#if defined(DEBUG_GP)
        console_log(gp, ">entry> ref instr ---");
#endif
        // we could test alignment here, but why? Only thing that could happen is a fault that immediately leaves RTL
        // through instruction interface such that µA would be temporarily aligned and a µA converge signaled. This
        // could lead to problems, because we simply did not see the corrupted instruction fetch propagate the µA

        // TODO: Optimize for instruction interface which usually does not read, or atleast can not read anything RTL
        // wise
        if (systeminterface_faulty_and_reference_aligned_)
        {

#if defined(DEBUG_GP)
            console_log(gp, "!wait! ref instr ---");
#endif
            // only wait for faulty transaction if the faulty interface has not yet issued something
            // if (!iwait_)
            //{
            //    sc_core::wait(faultyRTL_instr_tlm_finished_);
            //}
            sc_core::wait(clk_i_.negedge_event() | faultyRTL_instr_tlm_finished_);
            if (__UNLIKELY(!faultyRTL_instr_tlm_finished_.triggered()))
            {
                // we received the negative clock edge event before an answer from reference core. This means we are
                // misaligned w.r.t. transaction sequencing.
                systeminterface_faulty_and_reference_aligned_ = false;
            }
            else
            {
                // we've got a alignment signal from the reference core within this transaction evaluation cycle
                // return false;

#if defined(DEBUG_GP)
                console_log(gp, "!continue! ref instr ---");
#endif
                // sc_core::wait(faultyRTL_instr_tlm_finished_); // wait for the reference to process the alignment
                // check,
                //  TODO: place time-out here to handle possible hang scenes?
                // wait(clk_i_.negedge_event());

                if (fivp::matching_request(last_rtl_instr_gp_, gp))
                {
                    fivp::copy_response(last_rtl_instr_gp_, gp);
                }
                else
                {
                    // if (gp.get_command() == tlm::TLM_WRITE_COMMAND)
                    {
                        // TODO: INSTR is read-only, so it is not corrupting, but indicating misalignment
                        // we should use a more fine-grained distinction here. Some faults might be catchable later
#if defined(DEBUG_GP)
                        console_log(gp, "SYS I/O no longer aligned!");
#endif
                        systeminterface_faulty_and_reference_aligned_ = false;
                        // referenceRTL_data_tlm_finished_.notify(sc_core::SC_ZERO_TIME);
                        // referenceRTL_instr_tlm_finished_.notify(sc_core::SC_ZERO_TIME);
                    }
                    // the payloads are inequal, some fault produced a corrupted memory transaction or lead to a
                    // misalignment
                }
                // referenceRTL_instr_tlm_finished_.notify(
                //    sc_core::SC_ZERO_TIME); // notify the most-likely currently waiting reference RTL
            }
        }
        if (!systeminterface_faulty_and_reference_aligned_)
        {
            // if we are not aligned anymore we can simply let the reference core roam free. Just make sure it does not
            // write anything! However, let it read as it wishes... maybe we are lucky and they align in µA
            if (gp.get_command() == tlm::TLM_READ_COMMAND)
                (*instr_sock_i_)->b_transport(gp, delay);
            else
                gp.set_response_status(tlm::TLM_OK_RESPONSE);
        }
        // else
        {
            referenceRTL_instr_tlm_finished_.notify(sc_core::SC_ZERO_TIME);
        }

#if defined(DEBUG_GP)
        console_log(gp, "<exit< ref instr ---");
#endif
        break;
    case SwitchStatus::fast_forward_checkpoint:
        [[fallthrough]];
    case SwitchStatus::switch_up_pending:
        [[fallthrough]];
    case SwitchStatus::switching_up:
        [[fallthrough]];
    default:
        XREPORT_FATAL("Should be frozen Reference-RTL invoked "
                      "TransMuxer::b_transport_instr_reference()!");
    }
}
unsigned TransMuxer::transport_dbg_instr_reference(tlm::tlm_generic_payload &gp)
{
    // if(!fivpcore_.frontend().get_reference_run_active()) // ok in reference
    XREPORT_WARNING("TransMuxer::transport_dbg_instr_reference: Debug transports "
                    "should not be used by the RTL cores!");
    return transport_dbg_instr_faulty(gp);
}
void TransMuxer::b_transport_data_reference(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay)
{
    switch (switch_status_)
    {
    case SwitchStatus::rtl_ref_active:
    {
        if (gp.get_command() == tlm::TLM_READ_COMMAND)
            (*data_sock_i_)->b_transport(gp, delay);
        // transport_dbg_data_faulty(gp);
        else
            gp.set_response_status(tlm::TLM_OK_RESPONSE);
        break;
    }
    case SwitchStatus::switching_down:
        [[fallthrough]];
    case SwitchStatus::test_active:
#if defined(DEBUG_GP)
        console_log(gp, ">entry> ref data ---");
#endif
        // test alignment, on first violation let Reference read everything, but write nothing, maybe aligns again after
        // X cycles and let's µA tests converge

        if (systeminterface_faulty_and_reference_aligned_)
        {
#if defined(DEBUG_GP)
            console_log(gp, "!wait! ref data ---");
#endif
            // if (!dwait_)
            //{
            //     wait(faultyRTL_data_tlm_finished_);
            // }
            sc_core::wait(clk_i_.negedge_event() | faultyRTL_data_tlm_finished_);
            if (__UNLIKELY(!faultyRTL_data_tlm_finished_.triggered()))
            {
                // we received the negative clock edge event before an answer from reference core. This means we are
                // misaligned w.r.t. transaction sequencing.
                systeminterface_faulty_and_reference_aligned_ = false;
            }
            else
            {
#if defined(DEBUG_GP)
                console_log(gp, "!continue! ref data ---");
#endif
                // wait(faultyRTL_data_tlm_finished_); // wait for the reference to process the alignment check, TODO:
                //  place time-out here to handle possible hang scenes?

                if (fivp::matching_request(last_rtl_data_gp_, gp))
                {
                    fivp::copy_response(last_rtl_data_gp_, gp);
                }
                else
                {
                    // if (gp.get_command() == tlm::TLM_WRITE_COMMAND)
                    {
                        fivp::util::logging::LOG_OBLIGAT("Memory fault happened!");
                        systeminterface_faulty_and_reference_aligned_ =
                            false; // TODO, can we check here, that the access really would have made a difference?,
                                   // i.e., what about the target data and it not actually changing due to this access
                                   // -> masked output in case of volatile memory 0 = write(0)
                        // referenceRTL_data_tlm_finished_.notify(sc_core::SC_ZERO_TIME);
                        // referenceRTL_instr_tlm_finished_.notify(sc_core::SC_ZERO_TIME);
                    }
                    // the payloads are inequal, some fault produced a corrupted memory transaction or lead to a
                    // misalignment
                }
                // referenceRTL_data_tlm_finished_.notify(
                //     sc_core::SC_ZERO_TIME); // notify the most-likely currently waiting reference RTL
            }
        }
        if (!systeminterface_faulty_and_reference_aligned_)
        {
            // if we are not aligned anymore we can simply let the reference core roam free. Just make sure it does not
            // write anything! However, let it read as it wishes... maybe we are lucky and they align in µA
            if (gp.get_command() == tlm::TLM_READ_COMMAND)
                (*data_sock_i_)->b_transport(gp, delay);
            else
                gp.set_response_status(tlm::TLM_OK_RESPONSE);
        }
        // else
        {
            referenceRTL_data_tlm_finished_.notify(sc_core::SC_ZERO_TIME);
        }

#if defined(DEBUG_GP)
        console_log(gp, "<exit< ref data ---");
#endif
        break;
    case SwitchStatus::fast_forward_checkpoint:
        [[fallthrough]];
    case SwitchStatus::switch_up_pending:
        [[fallthrough]];
    case SwitchStatus::switching_up:
        [[fallthrough]];
    default:
        XREPORT_FATAL("Should be frozen Reference-RTL invoked "
                      "TransMuxer::b_transport_data_reference()!");
    }
}
unsigned TransMuxer::transport_dbg_data_reference(tlm::tlm_generic_payload &gp)
{
    if (!fivpcore_.frontend().get_reference_run_active())
        XREPORT_WARNING("TransMuxer::transport_dbg_data_reference: Debug transports "
                        "should not be used by the RTL cores!");
    return transport_dbg_data_faulty(gp);
}
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// ISS-CPU Transport Functions (Should only be used for volatile memory accesses, otherwise should DMI) ///////////////
void TransMuxer::b_transport_instr_iss(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay)
{
#if defined(DEBUG_GP)
    console_log(gp, "etiss instr ---");
#endif
    // XREPORT_WARNING("TransMuxer::b_transport_instr_iss is not the fast way. "
    //                 "Consider giving the ISS-CPU DMI!");
    (*instr_sock_i_)->b_transport(gp, delay);
}

unsigned TransMuxer::transport_dbg_instr_iss(tlm::tlm_generic_payload &gp)
{
#if defined(DEBUG_GP)
    console_log(gp, "etiss instr dbg");
#endif
    // XREPORT_WARNING("TransMuxer::transport_dbg_instr_iss is not the fast way. "
    //                 "Consider giving the ISS-CPU DMI!");
    return (*instr_sock_i_)->transport_dbg(gp);
}

void TransMuxer::b_transport_data_iss(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay)
{
#if defined(DEBUG_GP)
    console_log(gp, "<entry> etiss data ---");
#endif
    if (gp.is_dmi_allowed())
        XREPORT_FATAL("DMI is currently not supported data transactions in cpu_mux.cpp");

    switch (switch_status_)
    {
    case SwitchStatus::converge_iss:
        [[fallthrough]];
    case SwitchStatus::fast_forward_iss:
    {
        (*data_sock_i_)->b_transport(gp, delay);
        // TODO: CV32E40P does not have a address legal checking memory interface. ETISS does however, we could have
        // deviations since ETISS would throw a DUE in these cases, but the RTL might just ignore the invalid data
        // request.
#if defined(DEBUG_GP)
        console_log(gp, "etiss data ---");
        log_gp(gp);
#endif
    }
    break;
    case SwitchStatus::fast_forward_checkpoint:
        [[fallthrough]];
    case SwitchStatus::rtl_ref_active:
        [[fallthrough]];
    default:
        XREPORT_FATAL("Should-be-frozen ISS invoked TransMuxer::b_transport_data_iss()!");
    }
}
unsigned TransMuxer::transport_dbg_data_iss(tlm::tlm_generic_payload &gp)
{
#if defined(DEBUG_GP)
    console_log(gp, "<entry> etiss data dbg ---");
#endif
#if defined(DEBUG_GP)
    console_log(gp, "etiss data dbg");
#endif
    // XREPORT_WARNING("TransMuxer::transport_dbg_data_iss is not the fast way. "
    //                 "Consider giving the ISS-CPU DMI!");
    return (*data_sock_i_)->transport_dbg(gp);
}

/************************************************************************
 * Behaviorals                                                          *
 ************************************************************************/
void TransMuxer::advance_simulation(void)
{
    if (!CpuMultiplexerStructureBase::wait_event_syncedfivp(clk_i_.negedge_event()))
    {
        // FIVP stopped or detected program end. Let ETISS terminate.
    }
}

void TransMuxer::advance_simulation_pos_edge(void)
{
    if (!CpuMultiplexerStructureBase::wait_event_syncedfivp(clk_i_.posedge_event()))
    {
        // FIVP stopped or detected program end. Let ETISS terminate.
    }
}

MuxEvent_type TransMuxer::do_test_converge(void)
{
#if defined(FORCE_ISS)
    fivp::util::logging::LOG_OBLIGAT("!!!FORCING ISS!!!");
    fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_ISS);
    return MuxEvent_type::CONVERGE_ISS;
#elif defined(FORCE_RTL)
    fivp::util::logging::LOG_OBLIGAT("!!!FORCING RTL!!!");
    fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_RTL);
    return MuxEvent_type::CONVERGE_RTL;
#elif defined(FORCE_REFERENCE)
    fivp::util::logging::LOG_OBLIGAT("!!!FORCING REFERENCE!!!");
    fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_MASKED);
    return MuxEvent_type::CONVERGE_REFERENCE;
#else
    if (fivpcore_.frontend().get_force_converge_rtl())
    {
        fivp::util::logging::LOG_OBLIGAT("!!!FORCING RTL!!!");
        fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_RTL);
        // return MuxEvent_type::CONVERGE_ISS;
        return MuxEvent_type::CONVERGE_RTL;
    }
    return do_dynamic_cooldown<VRTLMODAPI_DIFF>(
        std::dynamic_pointer_cast<fivp::FaultInjector<VRTLMODAPI, VRTLMODAPI_DIFF>>(fault_injector_));
#endif
}

// Cold RTL execution requires no SRO/CRO or ISS coroutine. Existing accelerated
// modes retain their switch routines and state synchronization unchanged.
void TransMuxer::start_direct_rtl()
{
    get_faulty_signals().switch_and_tandem_enable_.write(true);
    get_reference_signals().switch_and_tandem_enable_.write(true);
    run_direct_rtl([this] { return wait_event_syncedfivp(clk_i_.negedge_event()); }, [] {});
}
