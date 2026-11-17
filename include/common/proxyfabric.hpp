// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file proxyfabric.hpp
/// @date 2021-02-21
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __PROXYFABRIC_PROXYFABRIC_HPP__
#define __PROXYFABRIC_PROXYFABRIC_HPP__

#include "plugin/plugin.hpp"
#include "util/macros.hpp"
#include "runtime/runtime.hpp"

#include <stdint.h>
#include <vector>
#include <memory>
#include <algorithm>

#include <systemc>

#include "util/types.hpp"

namespace pf
{

class ProxyFabric : public sc_core::sc_module
{
  public:
    SC_HAS_PROCESS(ProxyFabric);

    typedef enum RET
    {
        OK = 0,
        FAIL = -1,
    } ret_t;

    virtual ret_t init(void);

    void _run();
    virtual std::vector<size_t> run(uint64_t steps = uint64_t(-1), bool debug = false);

    virtual MainSimulationReturn_type final(void);

    virtual uint64_t get_time(void) const { return rt_.get_time<fivp::cc_t>(); }
    void request_tlm_termination(void) const { rt_.request_tlm_termination(); }

  public:
    ProxyFabric(fivp::runtime::ProxyRuntime &rt, sc_core::sc_module_name name = "proxyfabric")
        : sc_module(name)
        , rt_(rt)
    {
        SC_THREAD(_run);
    }
    virtual ~ProxyFabric(void) {}

    virtual int add_plugin(std::unique_ptr<plugin::Plugin> &&plugin)
    {
        static size_t id_ = 0;
        plugin->set_id(id_++);
        plugins_.push_back(std::move(plugin));
        return id_;
    }
    MainSimulationReturn_type finalize(void);

  protected:
    MainSimulationReturn_type main_ret_{ MainSimulationReturn_type::UNDEF };
    fivp::runtime::ProxyRuntime &rt_;
    std::vector<std::shared_ptr<plugin::Plugin>> plugins_{};
};

} // namespace pf

#endif /* __PROXYFABRIC_PROXYFABRIC_HPP__ */
