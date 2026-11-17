// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#ifndef FIVP_UQUINTUS_RTLCPU_H
#define FIVP_UQUINTUS_RTLCPU_H

#define N_IRQ_LINES 12
#define N_BOOT_ADDR_BITS 32

#include <systemc>
using namespace sc_core;
using namespace sc_dt;
#include "etiss-sc/tlm/generic/cpu_base.h"
#include "vp/dormant_isscpu.hpp"
#include "Vuquintus_vrtlmodapi.hpp"
#include "Vuquintus.h"
#include "vp/mif2tlm_bridge.h"
#include "multilevel/cpu_mux_base.hpp"

class TransMuxer;
namespace fivp
{
class FIVPCore;
}

using ISSCPU = fivp::DormantISSCPU;

class RTLCPU final : public etiss_sc::CPUBase
{
    fivp::FIVPCore const &fivpcore_;

  public:
    std::shared_ptr<VRTLMODAPI> rtl_;
    UquintusMemoryBridge instr_bridge_{ "instr_bridge" }, data_bridge_{ "data_bridge" };
    UquintusMemorySignals instr_signals_, data_signals_;
    sc_signal<bool> rst_n_{ "reset_n" }, pipeline_logging_enable_{ "pipeline_logging_enable" };

    struct ResetInverter : sc_module
    {
        sc_in<bool> in;
        sc_out<bool> out;
        void invert() { out.write(!in.read()); }
        SC_CTOR(ResetInverter)
        {
            SC_METHOD(invert);
            sensitive << in;
        }
    } reset_inverter_{ "reset_inverter" };

    RTLCPU(sc_module_name name, etiss_sc::CPUParams &&params, fivp::FIVPCore const &core);
    void setup() override {}
    void setup(fivp::mux_rtlcpu_ports_t<N_IRQ_LINES, N_BOOT_ADDR_BITS> &signals,
               fivp::mux_cpu_sockets_t<TransMuxer> &sockets);
    void bindIRQ(size_t id, sc_signal<bool> &irq) const override;
    std::vector<uint64_t> interface_state() const;
    void restore_interface(const std::vector<uint64_t> &state);
};

#endif
