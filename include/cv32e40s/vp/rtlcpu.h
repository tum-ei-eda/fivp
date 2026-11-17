// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file rtlcpu.h
/// @date 2023-11-20
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __CV32E40S_VP_RTLCPU_H__
#define __CV32E40S_VP_RTLCPU_H__

#define N_IRQ_LINES 12
#define N_BOOT_ADDR_BITS 32

#include <systemc>
using namespace sc_core;
using namespace sc_dt;

#include "etiss-sc/tlm/generic/cpu_base.h"
#include "vp/isscpu.hpp"

#define VRTLMODAPI Vcv32e40sVRTLmodAPI
#include "Vcv32e40s_vrtlmodapi.hpp"
#include "Vcv32e40s.h"

#include "vp/mif2tlm_bridge.h"

#include "util/types.hpp"

#include "vp/mif2tlm_bridge.h"
#define INSTR_BRIDGE_TYPE mif2tlm_bridge<32, 32, 4, 12, 2, 3, 5, false, true>
#define DATA_BRIDGE_TYPE mif2tlm_bridge<32, 32, 4, 12, 2, 3, 5, true, false>
#define INSTR_BRIDGE_SIGNALS_TYPE mif_signals<32, 32, 4, 12, 2, 3, 5>
#define DATA_BRIDGE_SIGNALS_TYPE mif_signals<32, 32, 4, 12, 2, 3, 5>

struct Vcv32e40sVRTLmodAPI;

namespace fivp
{
template <typename TLM_PARENT_T>
struct mux_cpu_sockets_t;
template <size_t N_IRQ>
struct mux_cpu_ports_t;
template <size_t N_IRQ, size_t BOOT_ADDR_WIDTH>
struct mux_rtlcpu_ports_t;

class FIVPCore;
} // namespace fivp
class TransMuxer;

class RTLCPU final : public etiss_sc::CPUBase
{
    fivp::FIVPCore const &fivpcore_;

  public:
    RTLCPU(sc_core::sc_module_name name, etiss_sc::CPUParams &&cpu_params, fivp::FIVPCore const &fivpcore);

    void setup(void) override {};
    void setup(fivp::mux_rtlcpu_ports_t<N_IRQ_LINES, N_BOOT_ADDR_BITS> &mux_signals,
               fivp::mux_cpu_sockets_t</*TLM_PARENT_T*/ TransMuxer> &mux_sockets);
    void bindIRQ(size_t id, sc_core::sc_signal<bool> &irq) const override;

    // sc_core::sc_in<bool> switch_and_tandem_en_i_{ "switch_and_tandem_en_i_" }; // INFO: gone into mux struct
    // sc_core::sc_in<sc_bv<32>> boot_addr_i_{ "boot_addr_i_" }; // INFO: gone into mux struct

    //  private:
    std::shared_ptr<VRTLMODAPI> rtl_{
        nullptr
    }; // needs to be shared to make usable by fivpcore->{faultinject_ trace_, etc.)

    // mutable so that they can be bound in inherited const function bindIRQ
    // private input interfaces because they should only be set via the inherited function bindIRQ
    // mutable sc_vector<sc_in<bool>> core_irq_srcs_{ "core_irq_srcs_", 12 }; // INFO: gone into mux struct

    // std::shared_ptr<INSTR_BRIDGE_TYPE> instr_bridge_;
    INSTR_BRIDGE_TYPE instr_bridge_; //{ "instr_bridge" };
    // std::shared_ptr<DATA_BRIDGE_TYPE> data_bridge_;
    DATA_BRIDGE_TYPE data_bridge_; //{ "data_bridge" };
    // std::shared_ptr<DATA_BRIDGE_TYPE> data_bridge_;

    // std::shared_ptr<sc_core::sc_module> instr_bridge_signals_;
    INSTR_BRIDGE_SIGNALS_TYPE instr_bridge_signals_; //{ "instr_bridge_signals" };
    // std::shared_ptr<sc_core::sc_module> data_bridge_signals_;
    DATA_BRIDGE_SIGNALS_TYPE data_bridge_signals_; //{ "instr_bridge_signals" };

    struct vrtl_signals
    {
        sc_core::sc_signal<bool> instr_gnt;
        sc_core::sc_signal<bool> data_gnt;
        sc_core::sc_signal<bool> pipeline_logging_enable;
        // sc_core::sc_signal<sc_bv<32>> boot_addr; // INFO: gone into mux struct

        sc_signal<bool> irq_software;
        sc_signal<bool> irq_timer;
        sc_signal<bool> irq_external;
        sc_signal<bool> fetch_enable;
        sc_signal<bool> scan_cg_en;
        sc_signal<sc_bv<16>> irq_fast;
        sc_signal<sc_bv<N_BOOT_ADDR_BITS>> boot_addr;
        sc_signal<sc_bv<32>> hart_id;
        sc_signal<bool> alert_major;
        sc_signal<bool> alert_minor;
    } vrtl_signals_; ///< core interfacing signals for CPU with vrtl core

    sc_core::sc_signal<bool> rst_n_{ "inv_reset_sig" }; // for Active Low RTL core reset

    class inverter final : public sc_core::sc_module
    {
      public:
        sc_core::sc_in<bool> in;
        sc_core::sc_out<bool> out;
        void invert_signal() { out = !in; }
        SC_CTOR(inverter)
        {
            SC_METHOD(invert_signal);
            sensitive << in;
        }
    };

    inverter reset_sig_inverter_{ "reset_sig_inverter" };
};

class ISSCPU final : public fivp::ISSCPU
{
  public:
    ISSCPU(sc_core::sc_module_name name, etiss_sc::CPUParams &&cpu_params, fivp::FIVPCore const &fivpcore);

    using fivp::ISSCPU::setup;
    void setup(fivp::mux_cpu_ports_t<N_IRQ_LINES> &, fivp::mux_cpu_sockets_t<TransMuxer> &) {}
};

#endif /*__CV32E40S_VP_RTLCPU_H__*/
