// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file fivpcore_impl.hpp
/// @date 2023-11-08
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_FIVPCORE_IMPL_HPP__
#define __COMMON_FIVPCORE_IMPL_HPP__

#include "multilevel/cpu_mux_structure.hpp" // this must be uncluded before fivpcore.hpp
#include "fivpcore.hpp"
#include "plugin/h5_macro_arch_dump_impl.hpp"
#include "plugin/h5_memory_dump_impl.hpp"

namespace fivp
{

// template implementations:
template <typename argvT, typename... lisT>
util::Frontend const *FIVPCore::createFrontend(int argc, argvT **argv, lisT... args_append)
{
    auto fe = std::make_unique<util::Frontend>();
    if (fe->init(argc, argv) == 0)
    {
        fe_ = std::move(fe);
    }
    else
    {
        etiss::shutdown();
    }
    return fe_.get();
}

template <typename vp_t, typename vpcfg_t>
vp_t *FIVPCore::createVP(vpcfg_t &cfg, etiss::Initializer *etiss_init)
{
    // RTLCPU setup runs during VP construction, before vp_ is assigned.
    boot_addr_ = cfg.getSubConfig("cpu").template get<uint64_t>("boot_addr");
    auto vp = std::make_unique<vp_t>(cfg, etiss_init, *this);
    auto ret = vp.get();
    vp_ = std::move(vp);
    return ret;
}

template <typename cpu_mux_t>
std::unique_ptr<cpu_mux_t> FIVPCore::createCpuMux(sc_module_name const name,
                                                  ::fivp::CpuMuxParams &&cpu_mux_params) const
{
    auto cpu_mux = std::make_unique<cpu_mux_t>(
        name, std::move(cpu_mux_params),
        // etiss_sc::make_cpu_params_struct(cpu_mux_params.name_, cpu_mux_params.etiss_init_, cpu_mux_params.num_irqs_,
        //                                  cpu_mux_params.irq_handler_type_),
        *this);
    cpu_mux_ = cpu_mux.get();
    return std::move(cpu_mux);
}

template <typename cpu_derived_t>
std::unique_ptr<cpu_derived_t> FIVPCore::createCPU(etiss_sc::CPUParams &&cpu_params) const
{
    std::string name = cpu_params.name_;
    auto cpu = std::make_unique<cpu_derived_t>(name, std::move(cpu_params), *this);
    return std::move(cpu);
}

template <typename soc_t, typename soc_params_t>
std::unique_ptr<soc_t> FIVPCore::createSoC(sc_module_name const name, soc_params_t &&spec_soc_params,
                                           etiss_sc::SoCParams &&soc_params,
                                           ::fivp::CpuMuxParams &&cpu_mux_params) const
{
    auto soc = std::make_unique<soc_t>(name, std::move(spec_soc_params), std::move(soc_params),
                                       std::move(cpu_mux_params), *this);
    return std::move(soc);
}

template <typename rtm_t>
rtm_t const *FIVPCore::createRuntimeExitManager(pf::ProxyFabric const *pf, std::string const &vrtl_core_name,
                                                const pf::util::Config &loadcfg)
{
    auto rtem = std::make_unique<rtm_t>("runtime", pf, vrtl_core_name, loadcfg, frontend().get_output_directory());

    if (!createISSRuntimeExitManager(rtem->get_exit_addresses())) // copy over RTL exit addresses to ISS
    {
        set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION_SETUP);
        util::logging::LOG_FATAL("FIVPCore::createRuntimeExitManager() - Failed to create ISS RuntimeExitManager!");
    }
    auto rtem_ptr = rtem.get();
    rtem_ = std::move(rtem);
    rtem_->init();

    get_max_cycle_count_as_time = [rtem_ptr, this](void) -> sc_time
    { return get_frequency() * rtem_ptr->get_max_cycles(); };

    return rtem_ptr;
}

template <typename mux_t, typename base_type_t>
std::unique_ptr<H5_MacroArchDumper<mux_t, base_type_t>> FIVPCore::createMacroArchEpilogue(
    std::filesystem::path output_path, std::filesystem::path h5_out_file_path, std::filesystem::path h5_group_path)
{
    auto march_dumper = std::make_unique<H5_MacroArchDumper<mux_t, base_type_t>>(
        *dynamic_cast<mux_t *>(cpu_mux_), output_path, h5_out_file_path, h5_group_path,
        frontend().get_boot_mode() == +Boot_type::FAST_FORWARD_ISS ||
            frontend().get_converge_mode() == +Converge_type::TEST_SWITCHUP);
    return march_dumper;
}

template <typename TlmTrace_t>
std::unique_ptr<H5_MemoryHash<TlmTrace_t>> FIVPCore::createMemoryHashEpilogue(
    TlmTrace_t &tlm_trace, util::IntervalList<size_t>::segments_t const &memory_intervals,
    std::filesystem::path output_path, std::filesystem::path h5_out_file_path, std::filesystem::path h5_group_path)
{
    auto memory_dumper = std::make_unique<H5_MemoryHash<TlmTrace_t>>(tlm_trace, memory_intervals, output_path,
                                                                     h5_out_file_path, h5_group_path);
    return memory_dumper;
}

template <typename vp_t, typename tlmtrace_t, typename rtltrace_t>
int FIVPCore::setup(tlmtrace_t *tlmtrace, rtltrace_t *rtl_trace_faulty, rtltrace_t *rtl_trace_reference)
{
    setup(); // setup everything that is not specific to a certain VP
    // return 0;
    if (vp_t *vp = dynamic_cast<vp_t *>(vp_.get()))
    {
        vp->setup(tlmtrace, rtl_trace_faulty, rtl_trace_reference);
        return 0;
    }
    return 1;
}

} // namespace fivp

#endif // __COMMON_FIVPCORE_IMPL_HPP__
