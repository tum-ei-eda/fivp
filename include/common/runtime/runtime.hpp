// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file runtime.hpp
/// @date 2021-06-22
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __PROXYFABRIC_RUNTIME_RUNTIME_HPP__
#define __PROXYFABRIC_RUNTIME_RUNTIME_HPP__

#include "runtime/runtime_states.hpp"
#include "util/types.hpp"

#include <systemc>
using namespace sc_core;

namespace fivp
{

typedef unsigned long long cc_t;
namespace runtime
{

typedef enum RETURN
{
    OK = 0,
    END_OF_SIM = 1,
    GENERIC_ERROR = -1
} ret_t;

class ProxyRuntime
{
    std::map<RuntimeState_enum_t, std::unique_ptr<RuntimeState>> state_map_;

    RuntimeState *prv_state_{ nullptr };
    RuntimeState *current_state_{ nullptr };
    bool tlm_termination_requested_{ false };

  public:
    virtual const sc_time &get_frequency(void) const = 0;

    virtual FastForward_type const &get_fast_forward_type(void) const = 0;
    virtual sc_time const &get_fast_forward_time_until(void) const = 0;
    virtual FastForwardEvent_type fast_forward_wait_event_blocking(void) const = 0;
    virtual MuxEvent_type mux_wait_event_blocking(long long timout_cycles = -1) const = 0;
    virtual MuxEvent_type mux_wait_event_nonblocking(void) const = 0;
    virtual void mux_event_notify(MuxEvent_type event) const = 0;
    virtual bool cleanup_wait_blocking(void) const = 0;

    template <typename sim_time_t>
    sim_time_t get_time(void) const;
    unsigned long get_time_ps(void) const;

    virtual RuntimeState::type_t get_current_state(void) const { return current_state_->get_state_type(); }

    virtual void stim_fi(void) const = 0;
    virtual void clock_spin(unsigned int num = 1) const = 0;

    virtual void prepare_iss(void) const = 0;

    virtual bool warm_up_postition_reached(void) const = 0;
    virtual bool fault_injection_pending(void) const = 0;
    virtual bool injection_postition_reached(void) const = 0;
    virtual bool injection_success(void) const = 0;
    virtual bool rtl_equal(void) const = 0;
    virtual bool system_equal(void) const = 0;
    virtual bool isa_equal(void) const = 0;
    virtual bool wrap_up_with_ref(void) const = 0;
    virtual bool wrap_up_with_error(void) const = 0;
    virtual bool done(void) const = 0;

    virtual MainSimulationReturn_type final(void) = 0;
    virtual uint64_t get_simulation_event_flags(void) const = 0;

    // The transaction callback can wake a runtime blocked in an ISS/mux wait.
    void request_tlm_termination(void);
    bool tlm_termination_requested(void) const { return tlm_termination_requested_; }

    ret_t step(void);
    virtual ret_t reset(void) = 0;

  public:
    ProxyRuntime(void);
    virtual ~ProxyRuntime(void) {}
};

} // namespace runtime
} // namespace fivp

#endif /* __PROXYFABRIC_RUNTIME_RUNTIME_HPP__ */
