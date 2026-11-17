// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file fivpcore.hpp
/// @date 2023-03-28
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_FIVPCORE_HPP__
#define __COMMON_FIVPCORE_HPP__

#include <systemc>
using namespace sc_core;
using namespace sc_dt;
#include <verilated.h>

#include <memory>
#include "util/types.hpp"
#include "util/frontend.hpp"
#include "util/epilogue.hpp"

#include "plugin/plugin.hpp"

#include "runtime/runtime.hpp"

// #include "multilevel/cpu_mux_base.hpp"
// #include "multilevel/cpu_mux_structure.hpp" // do not include! Needs itself fault_injector.hpp which needs this files
//(cyclic!) #include "multilevel/fault_injector.hpp" // do not include! Needs itself this header (cyclic!)
#include "multilevel/cpu_mux_behavior.hpp"
#include "multilevel/iss_terminate.hpp"

#include "plugin/h5_macro_arch_dump.hpp"
#include "plugin/h5_memory_dump.hpp"

#include "vp/vp.hpp"

#include "dhash/dhash.hpp"

namespace etiss
{
class Initializer;
}

namespace fivp
{

struct CpuMultiplexerStructureBase;
class FaultInjectorBase;
class VP;

class FIVPCore : public fivp::runtime::ProxyRuntime //, public std::enable_shared_from_this<FIVPCore>
{
    mutable uint64_t simulation_event_flags_{ 0 };
    uint64_t boot_addr_{ 0x80000080 };

    std::unique_ptr<fivp::util::Frontend> fe_{ nullptr };
    std::unique_ptr<fivp::VP> vp_{ nullptr };

    std::vector<std::unique_ptr<::util::Epilogue>> epilogues_{};

    mutable CpuMultiplexerStructureBase *cpu_mux_{ nullptr };
    mutable std::unique_ptr<pf::plugin::Plugin> rtem_{ nullptr };
    mutable std::shared_ptr<FaultInjectorBase> fi_{ nullptr };
    mutable std::shared_ptr<ISS_RuntimeExitManager> iss_rtem_{ nullptr };

  protected:
    // this should be moved into a fast forward control module which should be made a member of the core struct if
    // needed
    FastForward_type fast_forward_type_{ FastForward_type::EVENT };
    sc_time fast_forward_time_until_{ sc_core::SC_ZERO_TIME };
    mutable sc_event fast_forward_event_{ "fast_forward_event" };
    mutable std::queue<FastForwardEvent_type> fast_forward_event_queue_{};

    mutable sc_event mux_event_{ "mux_event" };
    mutable std::queue<MuxEvent_type> mux_event_queue_{};

  public:
    void setup(void); ///< private setup method. Call the template one to setup a specific VP
    FaultInjectorBase const &get_fault_injector(void) const { return *fi_; }

    void write_diff_mask_reference(mro_id_t const &mro_id) const;
#if defined(DHASH_ENABLED)
    void write_dhash_reference(dhash::Request const &hit_request, dhash::Response const &hit_response) const;
#endif
    uint64_t get_simulation_event_flags(void) const { return simulation_event_flags_; }
    void set_simulation_event_flag(SimulationEventFlags f) const { simulation_event_flags_ |= f._to_integral(); }
    void reset_simulation_event_flag(SimulationEventFlags f) const { simulation_event_flags_ &= ~(f._to_integral()); }

    RuntimeExitManager_type check_runtime_exit(void) const;
    typedef FastForwardEvent_type ff_events_t;
    const sc_time &get_frequency(void) const override;
    uint64_t get_boot_addr(void) const { return boot_addr_; }

    FastForward_type const &get_fast_forward_type(void) const { return fast_forward_type_; }
    sc_time const &get_fast_forward_time_until(void) const { return fast_forward_time_until_; }
    std::function<sc_time(void)> get_max_cycle_count_as_time;
    sc_event const &get_fast_forward_get_event_ref(void) const { return fast_forward_event_; }

    FastForwardEvent_type fast_forward_wait_event_blocking(void) const;
    void fast_forward_notify_event(ff_events_t event) const;
    sc_event const &get_mux_event_ref(void) const { return mux_event_; }
    bool cleanup_wait_blocking(void) const;
    MuxEvent_type mux_wait_event_blocking(long long timout_cycles = -1) const;
    MuxEvent_type mux_wait_event_nonblocking(void) const;
    void mux_event_notify(MuxEvent_type event) const;

    virtual void prepare_iss(void) const;
    const etiss_sc::Mem *getMem() const { return vp_->soc_->getMem("dram"); }
    // public pf::runtime::ProxyRuntime
    void stim_fi(void) const override;
    void clock_spin(unsigned int num = 1) const override;
    runtime::ret_t reset(void) override { return runtime::OK; }
    bool warm_up_postition_reached(void) const override;
    bool fault_injection_pending(void) const override;
    bool injection_postition_reached(void) const override;
    bool injection_success(void) const override;
    bool rtl_equal(void) const override { return false; }
    bool system_equal(void) const override { return false; }
    bool isa_equal(void) const override { return false; }
    bool wrap_up_with_ref(void) const override { return false; }
    bool wrap_up_with_error(void) const override { return false; }
    bool done() const override { return check_runtime_exit() != +RuntimeExitManager_type::CONTINUE; }
    // < public pf::runtime::ProxyRuntime

    // refactor this!
    SimulationMode get_sim_mode(void) const { return SimulationMode::vrtl; }
    unsigned long long switch_cycle_{ (unsigned long long)-1 };
    unsigned long long get_switch_cycle() const { return switch_cycle_; }
    std::map<fivp::cc_t, std::filesystem::path> const &get_legal_cro_ids(void) const;
    // < refactor

    fivp::util::Frontend const &frontend() const { return *fe_; }

    FIVPCore(void);
    virtual ~FIVPCore(void) = default;

    MainSimulationReturn_type final(void) override /* ProxyRuntime::final() */;

    // creators
    template <typename argvT, typename... lisT>
    util::Frontend const *createFrontend(int argc, argvT **argv, lisT... args_append);

    template <typename vp_t, typename vpcfg_t>
    vp_t *createVP(vpcfg_t &cfg, etiss::Initializer *etiss_init); ///< called from specific VP::VP()

    template <typename cpu_mux_t>
    std::unique_ptr<cpu_mux_t> createCpuMux(
        sc_module_name const name, ::fivp::CpuMuxParams &&cpu_mux_params) const; ///< called from specific SoC::SoC()

    // fivp::plugin::FaultInject const *createFaultInjection(void);
    template <typename fault_inject_t, typename vRTLmod_API_t>
    std::shared_ptr<fault_inject_t> createFaultInjection(std::shared_ptr<vRTLmod_API_t> faulty_api,
                                                         etiss_sc::CPU &iss_cpu, CpuMultiplexerBehavior &mux_bhv,
                                                         std::shared_ptr<vRTLmod_API_t> reference_api) const;

    template <typename vp_t, typename tlmtrace_t, typename rtltrace_t>
    int setup(tlmtrace_t *tlmtrace, rtltrace_t *rtl_trace_faulty, rtltrace_t *rtl_trace_reference);

    template <typename cpu_derived_t>
    std::unique_ptr<cpu_derived_t> createCPU(etiss_sc::CPUParams &&cpu_params) const;

    template <typename soc_t, typename soc_params_t>
    std::unique_ptr<soc_t> createSoC(sc_module_name const name, soc_params_t &&spec_soc_params,
                                     etiss_sc::SoCParams &&soc_params, fivp::CpuMuxParams &&cpu_mux_params) const;

    template <typename rtm_t>
    rtm_t const *createRuntimeExitManager(pf::ProxyFabric const *pf, std::string const &vrtl_core_name,
                                          const pf::util::Config &loadcfg);

    ISS_RuntimeExitManager const *createISSRuntimeExitManager(std::list<uint64_t> const &addrs);

    template <typename mux_t, typename base_type_t = fivp::xlen_t>
    std::unique_ptr<H5_MacroArchDumper<mux_t, base_type_t>> createMacroArchEpilogue(
        std::filesystem::path output_path, std::filesystem::path h5_out_file_path, std::filesystem::path h5_group_path);

    template <typename TlmTrace_t>
    std::unique_ptr<H5_MemoryHash<TlmTrace_t>> createMemoryHashEpilogue(
        TlmTrace_t &tlm_trace, util::IntervalList<size_t>::segments_t const &memory_intervals,
        std::filesystem::path output_path, std::filesystem::path h5_out_file_path, std::filesystem::path h5_group_path);

    template <typename epilogue_t>
    epilogue_t const *addEpilogue(std::unique_ptr<epilogue_t> epi, uint64_t simflag_triggers = 0)
    {
        auto ret = epi.get();
        epi->set_simflag_triggers(simflag_triggers);
        epilogues_.push_back(std::move(epi));
        return ret;
    }
};

template <typename fault_inject_t, typename vRTLmod_API_t>
std::shared_ptr<fault_inject_t> FIVPCore::createFaultInjection(std::shared_ptr<vRTLmod_API_t> faulty_api,
                                                               etiss_sc::CPU &iss_cpu, CpuMultiplexerBehavior &mux_bhv,
                                                               std::shared_ptr<vRTLmod_API_t> reference_api) const
{
    auto fi = std::make_shared<fault_inject_t>(faulty_api, *this, reference_api);
    if (auto ret = fi->init(iss_cpu, mux_bhv))
    {
        set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION_SETUP);
        util::logging::LOG_FATAL("FIVPCore::createFaultInjection() - Failed to init fault injection plugin. "
                                 "<FaultInjector>::init() returned [",
                                 std::to_string(ret), "]! SIM_FLAGS[", TO_HEXSTR_0x64(get_simulation_event_flags()),
                                 "]");
    }
    fi_ = fi;
    return fi;
}

} // namespace fivp

#endif /* __COMMON_FIVPCORE_HPP__ */
