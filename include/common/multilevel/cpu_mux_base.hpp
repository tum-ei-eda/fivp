// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cpu_mux_base.hpp
/// @date 2023-03-28
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_MULTILEVEL_CPU_MUX_BASE_HPP__
#define __COMMON_MULTILEVEL_CPU_MUX_BASE_HPP__

#include <systemc>
using namespace sc_core;
using namespace sc_dt;

#include <memory>

#include "targetdictionary.hpp"
#include "util/types.hpp"

#include "etiss-sc/tlm/generic/cpu_base.h"
#include "tlm_utils/simple_target_socket.h"

namespace etiss_sc
{

CPUParams make_cpu_params_struct(const std::string &name, etiss::Initializer *etiss_init, size_t num_irqs,
                                 etiss::InterruptType irq_handler_type);
CPUParams make_cpu_params_struct(const CPUParams &cpr, std::string const &new_name);

} // namespace etiss_sc

namespace fivp
{
class FIVPCore;

template <typename TLM_PARENT_T>
struct mux_cpu_sockets_t
{
    tlm_utils::simple_target_socket<TLM_PARENT_T> instr_sock_t_;
    tlm_utils::simple_target_socket<TLM_PARENT_T> data_sock_t_;
    mux_cpu_sockets_t(std::string const &prefix)
        : instr_sock_t_((prefix + "__DOT__instr_sock_t").c_str())
        , data_sock_t_((prefix + "__DOT__data_sock_t_").c_str())
    {
    }
    virtual ~mux_cpu_sockets_t(void) = default;
};

template <size_t N_IRQ = 12>
struct mux_cpu_ports_t
{
    sc_signal<bool> clk_; //{ "clk" };
    sc_signal<bool, SC_MANY_WRITERS>
        rst_; //{ "rst" }; // needs to be SC_MANY_WRITERS so that switch routines and forwarding routine may write.
    sc_vector<sc_signal<bool>> irq_; //{ "irq", N_IRQ };
    mux_cpu_ports_t(std::string const &prefix)
        : clk_((prefix + "__DOT__clk").c_str())
        , rst_((prefix + "__DOT__rst").c_str())
        , irq_((prefix + "__DOT__irq").c_str(), N_IRQ)
    {
    }
    virtual ~mux_cpu_ports_t(void) = default;
};

template <size_t N_IRQ = 12, size_t BOOT_ADDR_WIDTH = 32>
struct mux_rtlcpu_ports_t : public mux_cpu_ports_t<N_IRQ>
{
    sc_signal<bool> switch_and_tandem_enable_;    //{ "switch_and_tandem_enable" };
    sc_signal<sc_bv<BOOT_ADDR_WIDTH>> boot_addr_; //{ "boot_addr" };
    mux_rtlcpu_ports_t(std::string const &prefix)
        : mux_cpu_ports_t<N_IRQ>(prefix)
        , switch_and_tandem_enable_((prefix + "__DOT__switch_and_tandem_enable").c_str())
        , boot_addr_((prefix + "__DOT__boot_addr").c_str())
    {
    }

    virtual ~mux_rtlcpu_ports_t(void) = default;
};

} // namespace fivp

#endif
