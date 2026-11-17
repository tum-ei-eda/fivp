// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file proxyfabric.cpp
/// @date 2021-05-31
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "proxyfabric.hpp"
#include <chrono>
#include <sstream>
#include <iomanip>

#include "util/logging.hpp"

#ifdef PERF_MEASUREMENT
#include "util/performance.hpp"
extern fivp::util::Performance_Measurements_Handler &__PERF__;
#endif

namespace pf
{

ProxyFabric::ret_t ProxyFabric::init(void)
{
    ret_t ret = RET::OK;

    plugins_.erase(std::remove_if(plugins_.begin(), plugins_.end(),
                                  [this](auto p) { return p->init() != plugin::Plugin::RET::OK; }),
                   plugins_.end());

    if (ret == RET::OK)
    {
        rt_.reset();
    }

    return ret;
}

void ProxyFabric::_run(void)
{
    fivp::util::logging::LOG_DEBUG("ProxyFabric::_run()");
    std::clock_t startCPUTime = clock(); // clock() returns CPU time on Linux and wall time on Windows
    auto startWallTime =
        std::chrono::system_clock::now(); // system_clock has wall clock time from the system-wide realtime clock

    auto pf_ret = run();
#ifdef PERF_MEASUREMENT
    __PERF__.simulation().stop();
    __PERF__.epilogue();
#endif
    std::clock_t endCPUTime = clock();
    auto endWallTime = std::chrono::high_resolution_clock::now();
    double CPUTime = double(endCPUTime - startCPUTime) / double(CLOCKS_PER_SEC);
    std::chrono::duration<double> wallTime = endWallTime - startWallTime;
    auto cycles = get_time();
    double mips = double(cycles) / CPUTime / 1000000.0;
    std::stringstream ss;
    ss << std::endl;
    ss << "*************************************" << std::endl;
    ss << "*  CPU Simulation Time: " << std::setw(8) << std::setprecision(6) << CPUTime << " s  *" << std::endl;
    ss << "* Wall Simulation Time: " << std::setw(8) << std::setprecision(6) << wallTime.count() << " s  *"
       << std::endl;
    ss << "*       Simulated Time: " << std::setw(11) << sc_core::sc_time_stamp() << " *" << std::endl;
    ss << "*     Simulated Cycles: " << std::setw(8) << std::dec << cycles << "    *" << std::endl;
    ss << "*   Performance (MIPS): " << std::setw(8) << std::fixed << std::setprecision(6) << mips << "    *"
       << std::endl;
    ss << "*************************************" << std::endl;

    main_ret_ = final();

    sc_core::sc_stop();
    fivp::util::logging::LOG_OBLIGAT(ss.str());
}

std::vector<size_t> ProxyFabric::run(uint64_t steps, bool debug)
{
    std::vector<size_t> ret{};
    bool stop = false;
    for (; (steps > 0) && (!stop); --steps)
    {

        if (rt_.step() == fivp::runtime::END_OF_SIM)
            break;

        plugins_.erase(std::remove_if(plugins_.begin(), plugins_.end(),
                                      [&, this](auto p)
                                      {
                                          plugin::Plugin::ret_t pret = p->eval(rt_.get_time<fivp::cc_t>());
                                          switch (pret)
                                          {
                                          case plugin::Plugin::RET::SELF_REMOVE:
                                              p->final(rt_.get_time<fivp::cc_t>());
                                              return true;
                                              break;
                                          case plugin::Plugin::RET::EXCEPT:
                                              stop = true;
                                              return false;
                                              break;
                                          default: // OK -> don't remove
                                              return false;
                                          }
                                          return false;
                                      }),
                       plugins_.end());
    }
    return ret;
};

MainSimulationReturn_type ProxyFabric::final(void)
{
    ret_t ret = RET::OK;
    // clean up all plugins
    plugins_.erase(std::remove_if(plugins_.begin(), plugins_.end(), [this](auto p)
                                  { return p->final(rt_.get_time<fivp::cc_t>()) != plugin::Plugin::RET::OK; }),
                   plugins_.end());
    // clean-up runtime aka. fivp and its tree (vp/soc/mux/cpus/---)

    return rt_.final();
}

MainSimulationReturn_type ProxyFabric::finalize(void)
{
    std::stringstream ss;
    ss << std::hex << "0x" << rt_.get_simulation_event_flags();
    if (fivp::types::is_error(main_ret_))
    {
        fivp::util::logging::LOG_ERROR("sc_main(): returns with ", std::to_string(main_ret_._to_integral()),
                                       main_ret_._to_string(), " SIM_FLAGS[", ss.str(), "]");
    }
    else
    {
        fivp::util::logging::LOG_OBLIGAT("sc_main(): returns with ", std::to_string(main_ret_._to_integral()),
                                         " SIM_FLAGS[", ss.str(), "]");
    }
    return main_ret_;
}

} // namespace pf
