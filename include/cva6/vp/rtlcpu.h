// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

#ifndef FIVP_CVA6_RTLCPU_H
#define FIVP_CVA6_RTLCPU_H
#define N_IRQ_LINES 12
#define N_BOOT_ADDR_BITS 64
#include <systemc>
using namespace sc_core;
using namespace sc_dt;
#include "etiss-sc/tlm/generic/cpu_base.h"
#include "etiss-sc/tlm/generic/cpu.h"
#include "Vcva6_vrtlmodapi.hpp"
#include "Vcva6.h"
#include "tlm_utils/simple_target_socket.h"
#include "tlm_utils/simple_initiator_socket.h"
#include "tlm-bridges/axi2tlm-bridge.h"
#include "test-modules/signals-axi.h"
#include "multilevel/cpu_mux_base.hpp"
#include "util/types.hpp"
#include "vp/dormant_isscpu.hpp"

class TransMuxer;
namespace fivp
{
class FIVPCore;
}
class RTLCPU final : public etiss_sc::CPUBase
{
    fivp::FIVPCore const &fivpcore_;

  public:
    using bridge_t = axi2tlm_bridge<64, 64, 4, 8, 1, 1, 1, 1, 1, 1, 0, 64>;
    using signals_t = AXISignals<64, 64, 4, 8, 1, 1, 1, 1, 1, 1>;
    std::shared_ptr<VRTLMODAPI> rtl_;
    bridge_t bridge_;
    signals_t bridge_signals_;
    sc_signal<bool> rst_n_{ "reset_n" };
    sc_signal<bool> pipeline_logging_enable_{ "pipeline_logging_enable" };
    sc_signal<bool> debug_req_{ "debug_req" };
    sc_signal<sc_bv<64>> hart_id_{ "hart_id" };
    // CVA6 has one unified AXI master; bind the unused inherited instruction
    // initiator to its framework socket so SystemC sees a complete hierarchy.
    tlm_utils::simple_initiator_socket<RTLCPU> unused_instr_{ "unused_instr" };
    struct inverter : sc_module
    {
        sc_in<bool> in;
        sc_out<bool> out;
        void invert() { out.write(!in.read()); }
        SC_CTOR(inverter)
        {
            SC_METHOD(invert);
            sensitive << in;
        }
    } inverter_{ "reset_inverter" };

    RTLCPU(sc_module_name name, etiss_sc::CPUParams &&params, fivp::FIVPCore const &core);
    void setup() override {}
    void setup(fivp::mux_rtlcpu_ports_t<N_IRQ_LINES, N_BOOT_ADDR_BITS> &signals,
               fivp::mux_cpu_sockets_t<TransMuxer> &sockets);
    void bindIRQ(size_t id, sc_signal<bool> &irq) const override;
};
using ISSCPU = fivp::DormantISSCPU;

#endif
