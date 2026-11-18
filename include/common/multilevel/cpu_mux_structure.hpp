// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cpu_mux_structure.hpp
/// @date 2023-04-03
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_MULTILEVEL_CPU_MUX_STRUCTURE_HPP__
#define __COMMON_MULTILEVEL_CPU_MUX_STRUCTURE_HPP__

#include <systemc>
using namespace sc_core;
using namespace sc_dt;

#include "etiss-sc/tlm/generic/cpu_base.h"
#include "etiss-sc/tlm/generic/cpu.h"
#include "etiss-sc/utils/xreport.hpp"

#include "multilevel/cpu_mux_base.hpp"

#include "multilevel/switch_system.hpp"
#include "multilevel/fault_injector.hpp"

#include "multilevel/refinementmap.hpp"

namespace fivp
{
class FIVPCore;

struct CpuMultiplexerStructureBase
{
    constexpr static const char *FAULTY_RTL_CPU_NAME{ "faulty_cpu" };
    constexpr static const char *REFERENCE_RTL_CPU_NAME{ "reference_cpu" };
    constexpr static const char *ISS_CPU_NAME{ "iss_cpu" };
    std::shared_ptr<fivp::SwitchSystemReferenceCallback> reference_plugin_{ nullptr };
    std::shared_ptr<fivp::FaultInjectorBase> fault_injector_{ nullptr };

    virtual etiss_sc::CPU &get_iss_cpu(void) = 0;
    virtual etiss::VirtualStruct &get_iss_virtualstruct(void) = 0;

    virtual std::vector<unsigned> get_CSRs(void) const = 0;

    virtual std::vector<std::pair<std::string, uint64_t>> get_cpus_program_counters(void) const = 0;

    fivp::uid_entry_t fault_uid_;

    sc_core::sc_event e_sync_fivp;
    void notify(void) { e_sync_fivp.notify(); }

    template <typename event_t>
    bool wait_event_syncedfivp(event_t &e)
    {
        auto &scevt = e_sync_fivp;
        wait(e | scevt);
        if (scevt.triggered())
        {
            return false;
        }
        return true;
    }

    virtual void remove_iss_switchplugin(void) = 0;

    // Capture terminal comparison evidence before the final epilogues sample
    // architectural state. Cores without terminal comparison retain their
    // existing finalization behavior.
    virtual bool capture_terminal_state(void) { return true; }

    CpuMultiplexerStructureBase(void) = default;
    virtual ~CpuMultiplexerStructureBase(void) = default;
};

template <typename TLM_PARENT_T, size_t N_CPU, size_t N_IRQ = 12>
class CpuMultiplexerStructure : public CpuMultiplexerStructureBase, public etiss_sc::CPUBase
{
  public:
    size_t cpus_created_{ 0 };

  public:
    template <typename ureg_t>
    ureg_t read_corresponding_iss_reg(RefinementMap::RegBase<ureg_t> const &vrtl_reg) const;
    template <typename ureg_t>
    bool write_corresponding_iss_reg(RefinementMap::RegBase<ureg_t> const &vrtl_reg, ureg_t data);

    void remove_iss_switchplugin(void) override { get_iss_cpu().get_core()->removePlugin(reference_plugin_); }
    etiss_sc::CPU &get_iss_cpu(void) { return *dynamic_cast<etiss_sc::CPU *>(cpus_.at(ISS_CPU_NAME).get()); }
    etiss::VirtualStruct &get_iss_virtualstruct(void) { return *get_iss_cpu().get_core_struct(); }

    virtual void setupDMI(uint64_t addr) = 0;

    template <typename vRTLmodAPI_t, typename vRTLmod_diffAPI_t>
    int setup(std::shared_ptr<vRTLmodAPI_t> api, fivp::FIVPCore const &fivpcore, CpuMultiplexerBehavior &mux_bhv,
              std::shared_ptr<vRTLmodAPI_t> reference_api = nullptr);

    virtual void setup() override;

    virtual void bindIRQ(size_t id, sc_core::sc_signal<bool> &irq) const override
    {
        if (id >= N_IRQ)
            XREPORT_FATAL("not enough interrupts in CpuMultiplexerStructure<>::bindIRQ()");

        irq_i_[id](irq);
    }

    // own stuff

    std::map<std::string, std::unique_ptr<etiss_sc::CPUBase>> cpus_; // this needs specification thus smart pointer
    std::map<std::string, std::unique_ptr<mux_cpu_ports_t<N_IRQ>>>
        cpus_ports_; // this needs specification thus smart pointer
    std::map<std::string, std::unique_ptr<mux_cpu_sockets_t<TLM_PARENT_T>>>
        cpus_sockets_; // we can make this a fixed type

    mutable sc_vector<sc_in<bool>> irq_i_{ "irq_i_", N_IRQ }; ///< interrupt input lines to be muxed to member cpus

    template <typename CPU_T, typename CPU_PORTS_T>
    // CPU_T const *add_cpu(std::string const &cpu_name, etiss_sc::CPUParams &&cpu_params)
    CPU_T const *add_cpu(sc_module_name const name_, etiss_sc::CPUParams &&cpu_params, FIVPCore const &fivpcore);

    CpuMultiplexerStructure(sc_core::sc_module_name name, etiss_sc::CPUParams &&cpu_params);

    CpuMultiplexerStructure(const std::string &name, etiss::Initializer *etiss_init,
                            etiss::InterruptType irq_handler_type = etiss::EDGE_TRIGGERED);

    virtual ~CpuMultiplexerStructure(void) = default;

    virtual void final(void) override
    {
        for (auto &[name, cpu] : cpus_)
            cpu->final();

        // The ISS must release its ETISS core before FIVPCore calls etiss::shutdown().
        cpus_.erase(ISS_CPU_NAME);

        // final() runs inside the SystemC evaluation phase. Keep RTL modules alive
        // until normal destruction after sc_start() returns: their channels (such
        // as CVA6's AXI signals) may still be queued for this delta's update phase.
    }
};

} // namespace fivp

#endif // __COMMON_MULTILEVEL_CPU_MUX_STRUCTURE_HPP__
