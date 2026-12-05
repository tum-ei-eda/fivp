// SPDX-License-Identifier: Apache-2.0
// Copyright 2021-2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file main.cpp
/// @date 2021-10-26
/// @modified 2023-11-21
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifdef PERF_MEASUREMENT
#include "util/performance.hpp"
fivp::util::Performance_Measurements_Handler &__PERF__{ fivp::util::Performance_Measurements_Handler::i() };
#endif

#include "fivpcore_impl.hpp"
// #include "fivpcore.hpp"

#include <systemc>
#include "etiss-sc/utils/logging.h"

// #include "vp/vp.h"
// #include "vp/soc.h"
#include "vp/transmuxer.h"
#include <verilated.h>
#if VM_TRACE
#include <verilated_vcd_sc.h>
#endif
#include "verilated_vpi.h"
#include "pf/plugin/runtime.hpp"
#include "pf/plugin/rtltrace.hpp"

#include "util/frontend.hpp"
#include "util/logger.hpp"
#include "proxyfabric.hpp"

#include "plugin/tlmtrace.hpp"
#include "plugin/h5_tlmtrace_impl.hpp"
#include "plugin/posixfifotrace.hpp"

#include "uart.h"
#include "experimental/external_uart_device.h"
#include "etiss-sc/utils/config.h"

#include "vp/vp_impl.hpp"

#if !defined(FIVP_NAME)
#error "FIVP_NAME preprocessor macro not defined!"
#endif
#if !defined(FIVP_SOC_NAME)
#error "FIVP_SOC_NAME preprocessor macro not defined!"
#endif
#if !defined(FIVP_VP_NAME)
#error "FIVP_VP_NAME preprocessor macro not defined!"
#endif
#if !defined(N_FIVP_TRANSMUXER_TLM_SOCKETS)
#error "N_FIVP_TRANSMUXER_TLM_SOCKETS preprocessor macro not defined!"
#endif

int sc_main(int argc, char **argv)
{
#ifdef PERF_MEASUREMENT
    __PERF__.launch().stop();
#endif
#ifdef PERF_MEASUREMENT
    __PERF__.setup();
#endif
    auto pcore = std::make_shared<fivp::FIVPCore>();
    fivp::FIVPCore &core = *pcore;

    if (!core.createFrontend(argc, argv))
    {
        return 1;
    }

    if (core.frontend().get_checkpoint_segment() && std::string(PP_TO_STR(FIVP_NAME)) != "uquintus")
    {
        std::cerr << "checkpoint_segment is implemented only for Uquintus" << std::endl;
        return 1;
    }

    if (core.frontend().get_simulation_mode() == +SimulationLevel_type::RTL)
    {
        // Initialize RTL plusarg queries without forwarding FIVP or ETISS arguments.
        const char *verilator_argv[] = { "fivp" };
        Verilated::commandArgs(1, verilator_argv);
    }
    // Handling of reports
    // sc_report_handler::set_log_file_name("vp_logging");   //Logging file

    // Configure ProxyFabric:
    // 1) Use defaults
    pf::util::SectionConfig<decltype("plugins"_tstr)> plugincfg;
    // 2) Load/Replace with sets from ext. config file
    plugincfg.loadFromFile(core.frontend().get_pf_plugins_config_path());

    // Configure VP:
    // 1) Use defaults
    FIVPDefaultConfig vpcfg;
    // 2) Load/Replace with sets from ext. config file
    std::string vp_cfg_fpath;
    if ((vp_cfg_fpath = core.frontend().get_vp_config_path()) != "")
    {
        vpcfg.loadFromFile(vp_cfg_fpath);
    }

    // Instantiate proxyfabric
    pf::ProxyFabric pf{ core };
    // Instantiate VP

    auto vp = core.createVP<FIVP<TransMuxer, RTLTrace, N_FIVP_TRANSMUXER_TLM_SOCKETS>>(
        vpcfg, core.frontend().get_etiss_init()); // etiss_init);

    RTLTrace *rtl_trace_faulty = nullptr;
    RTLTrace *rtl_trace_reference = nullptr;
    vrtlfi::plugin::TlmTrace<N_FIVP_TRANSMUXER_TLM_SOCKETS> *tlmtrace = nullptr;

    switch (core.frontend().get_simulation_mode())
    {
    case SimulationLevel_type::RTL:
    {
        core.createRuntimeExitManager<RuntimeManager>(
            &pf, fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.", PP_TO_STR(FIVP_RTL_TOP_NAME)),
            plugincfg); // the core name is hardcoded, e.g. "cv32e40p-soc.faulty_cpu.vRTLmod.cv32e40p"

        if (core.frontend().get_out_type() == +Output_type::HDF5)
        {
            auto plugin_rtl_trace_faulty = std::make_unique<H5_RTLTrace>(
                "pipelinetrace0", &pf,
                fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.", PP_TO_STR(FIVP_RTL_TOP_NAME)),
                plugincfg, core.frontend().get_output_directory(), core.frontend().get_h5_out_file(),
                core.frontend()
                    .get_h5_out_group()); // the core name is hardcoded, e.g. "cv32e40p-soc.faulty_cpu.vRTLmod.cv32e40p"

            if (plugin_rtl_trace_faulty->has_segments()) // only keep the plugin if we have something to trace
            {
                rtl_trace_faulty = plugin_rtl_trace_faulty.get();
                core.addEpilogue(std::move(plugin_rtl_trace_faulty),
                                 +SimulationEventFlags::FINISHED_RTL // can have SDC
                                     | +SimulationEventFlags::FINISHED_TLM_RANGE |
                                     +SimulationEventFlags::FINISHED_ISS // can have SDC
#if defined(DEBUG)
                                     | +SimulationEventFlags::FINISHED_MASKED      // can be ignored
                                     | +SimulationEventFlags::FINISHED_DIFF_MASKED // can be looked up
#endif
                                     | +SimulationEventFlags::ERROR // also any ERROR
                                     |
                                     +SimulationEventFlags::CHECKPOINT_CREATE_SUCCESSFUL // also for all reference runs
                );
            }
        }
        else
        {
            auto plugin_rtl_trace_faulty = std::make_unique<RTLTrace>(
                "pipelinetrace0", &pf,
                fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.faulty_cpu.vRTLmod.", PP_TO_STR(FIVP_RTL_TOP_NAME)),
                plugincfg,
                core.frontend().get_output_directory()); // the core name is hardcoded, e.g.
                                                         // "cv32e40p-soc.faulty_cpu.vRTLmod.cv32e40p"

            if (plugin_rtl_trace_faulty->has_segments()) // only keep the plugin if we have something to trace
            {
                rtl_trace_faulty = plugin_rtl_trace_faulty.get();
                pf.add_plugin(std::move(plugin_rtl_trace_faulty));
            }
        }

        switch (core.frontend().get_converge_mode())
        {
        case Converge_type::TEST_MASK:
            [[fallthrough]];
        case Converge_type::TEST_SWITCHUP:
        {
            if (core.frontend().get_out_type() == +Output_type::HDF5)
            {
                if (false)
                {
                    auto plugin_rtl_trace_reference = std::make_unique<H5_RTLTrace>(
                        "pipelinetrace1", &pf,
                        fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                           PP_TO_STR(FIVP_RTL_TOP_NAME)),
                        plugincfg, core.frontend().get_output_directory(), core.frontend().get_h5_out_file(),
                        core.frontend().get_h5_out_group()); // the core name is hardcoded, e.g.
                                                             // "cv32e40p-soc.faulty_cpu.vRTLmod.cv32e40p"

                    if (plugin_rtl_trace_reference
                            ->has_segments()) // only keep the plugin if we have something to trace
                    {
                        rtl_trace_reference = plugin_rtl_trace_reference.get();
                        core.addEpilogue(
                            std::move(plugin_rtl_trace_reference),
                            +SimulationEventFlags::FINISHED_RTL // can have SDC
                                | +SimulationEventFlags::FINISHED_TLM_RANGE |
                                +SimulationEventFlags::FINISHED_ISS // can have SDC
#if defined(DEBUG)
                                | +SimulationEventFlags::FINISHED_MASKED      // can be ignored
                                | +SimulationEventFlags::FINISHED_DIFF_MASKED // can be looked up
#endif
                                | +SimulationEventFlags::ERROR                        // also any ERROR
                                | +SimulationEventFlags::CHECKPOINT_CREATE_SUCCESSFUL // also for all reference runs
                        );
                    }
                }
            }
            else
            {
                auto plugin_rtl_trace_reference = std::make_unique<RTLTrace>(
                    "pipelinetrace1", &pf,
                    fivp::util::concat(PP_TO_STR(FIVP_SOC_NAME), ".cpu.reference_cpu.vRTLmod.",
                                       PP_TO_STR(FIVP_RTL_TOP_NAME)),
                    plugincfg,
                    core.frontend().get_output_directory());    // the core name is hardcoded, e.g.
                                                                // "cv32e40p-soc.faulty_cpu.vRTLmod.cv32e40p"
                if (plugin_rtl_trace_reference->has_segments()) // only keep the plugin if we have something to trace
                {
                    rtl_trace_reference = plugin_rtl_trace_reference.get();
                    pf.add_plugin(std::move(plugin_rtl_trace_reference));
                }
            }
        }
        break;
        default:
            break;
        }
    }
    break;
    case SimulationLevel_type::ISS:
    {
        switch (core.frontend().get_converge_mode())
        {
        case Converge_type::TEST_MASK:
            break;
        case Converge_type::TEST_SWITCHUP:
            break;
        default:
            break;
        }
    }
    break;
    default:
        std::cerr << "Failed to setup Virtual Platform" << std::endl;
        core.final();
        return 0;
        break;
    }

    if (core.frontend().get_out_type() == +Output_type::HDF5)
    {
        auto plugin_tlmtrace = std::make_unique<H5_TlmTrace<N_FIVP_TRANSMUXER_TLM_SOCKETS, fivp::xlen_t, fivp::xlen_t>>(
            "tlmtrace", &pf, plugincfg, core.frontend().get_output_directory(), core.frontend().get_h5_out_file(),
            core.frontend().get_h5_out_group());
        tlmtrace = plugin_tlmtrace.get();
        core.addEpilogue(std::move(plugin_tlmtrace),
                         +SimulationEventFlags::FINISHED_RTL // can have SDC
                             | +SimulationEventFlags::FINISHED_TLM_RANGE |
                             +SimulationEventFlags::FINISHED_ISS // can have SDC
#if defined(DEBUG)
                             | +SimulationEventFlags::FINISHED_MASKED      // can be ignored
                             | +SimulationEventFlags::FINISHED_DIFF_MASKED // can be looked up
#endif
                             | +SimulationEventFlags::ERROR                        // also any ERROR
                             | +SimulationEventFlags::CHECKPOINT_CREATE_SUCCESSFUL // also for all reference runs
        );

        if (core.frontend().get_eos_macro_arch_dump())
        {
            auto macro_dumper = core.createMacroArchEpilogue<TransMuxer, fivp::xlen_t>(
                core.frontend().get_output_directory(), core.frontend().get_h5_out_file(),
                core.frontend().get_h5_out_group());

            core.addEpilogue(std::move(macro_dumper),
                             +SimulationEventFlags::FINISHED_RTL // can have SDC
                                 | +SimulationEventFlags::FINISHED_TLM_RANGE |
                                 +SimulationEventFlags::FINISHED_ISS // can have SDC
#if defined(DEBUG)
                                 | +SimulationEventFlags::FINISHED_MASKED      // can be ignored
                                 | +SimulationEventFlags::FINISHED_DIFF_MASKED // can be looked up
#endif
                                 | +SimulationEventFlags::ERROR                        // also any ERROR
                                 | +SimulationEventFlags::CHECKPOINT_CREATE_SUCCESSFUL // also for all reference runs
            );
        }

        if (auto memory_dumps = core.frontend().get_eos_memory_dumps())
        {
            auto memory_dumper = core.createMemoryHashEpilogue<vrtlfi::plugin::TlmTrace<N_FIVP_TRANSMUXER_TLM_SOCKETS>>(
                *tlmtrace, *memory_dumps, core.frontend().get_output_directory(), core.frontend().get_h5_out_file(),
                core.frontend().get_h5_out_group());

            core.addEpilogue(std::move(memory_dumper),
                             +SimulationEventFlags::FINISHED_RTL // can have SDC
                                 | +SimulationEventFlags::FINISHED_TLM_RANGE |
                                 +SimulationEventFlags::FINISHED_ISS // can have SDC
#if defined(DEBUG)
                                 | +SimulationEventFlags::FINISHED_MASKED      // can be ignored
                                 | +SimulationEventFlags::FINISHED_DIFF_MASKED // can be looked up
#endif
                                 | +SimulationEventFlags::ERROR                        // also any ERROR
                                 | +SimulationEventFlags::CHECKPOINT_CREATE_SUCCESSFUL // also for all reference runs
            );
        }
    }
    else // LEGACY +Output_type::FS
    {
        auto plugin_tlmtrace = std::make_unique<vrtlfi::plugin::TlmTrace<N_FIVP_TRANSMUXER_TLM_SOCKETS>>(
            "tlmtrace", &pf, plugincfg, core.frontend().get_output_directory());
        tlmtrace = plugin_tlmtrace.get();
        pf.add_plugin(std::move(plugin_tlmtrace));
    }

    // TODO: this is buggy as ****, do in hdf5
    // auto posix = std::make_unique<vrtlfi::plugin::PosixFifoTrace>("uarttrace0", &pf, plugincfg,
    //                                                              core.frontend().get_output_directory());
    // pf.add_plugin(std::move(posix));

    if (core.setup<FIVP<TransMuxer, RTLTrace, N_FIVP_TRANSMUXER_TLM_SOCKETS>>(tlmtrace, rtl_trace_faulty,
                                                                              rtl_trace_reference) != 0)
    {
        std::cerr << "Simulation mode [" << core.frontend().get_simulation_mode()._to_string() << "] not supported."
                  << std::endl;
        core.final();
        return 1;
    }

    pf.init();

#ifdef PERF_MEASUREMENT
    __PERF__.setup().stop();
    __PERF__.simulation();
#endif
    sc_core::sc_start();

    return pf.finalize(); // returns an indicator
}
