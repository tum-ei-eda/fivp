// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file runtime.cpp
/// @date 2023-01-02
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "runtime/runtime.hpp"
#include "runtime/runtime_states.hpp"

#include <systemc>
using namespace sc_core;
using namespace sc_dt;

namespace fivp
{
namespace runtime
{

template <>
sc_time ProxyRuntime::get_time<sc_time>(void) const
{
    return sc_time_stamp();
}
template <>
double ProxyRuntime::get_time<double>(void) const
{
    return (sc_time_stamp().to_seconds() / get_frequency().to_seconds());
}
template <>
cc_t ProxyRuntime::get_time<cc_t>(void) const
{
    cc_t ret = static_cast<cc_t>(sc_time_stamp() / get_frequency());
    return ret;
}

unsigned long ProxyRuntime::get_time_ps(void) const
{
    return static_cast<unsigned long>(get_time<double>() * 1e12);
}

ProxyRuntime::ProxyRuntime()
{
    state_map_ = std::move(create_RuntimeStateFabric(this));
    current_state_ = state_map_.at(RuntimeState::type_t::INIT).get();
}

void ProxyRuntime::request_tlm_termination(void)
{
    if (!tlm_termination_requested_)
    {
        tlm_termination_requested_ = true;
        mux_event_notify(MuxEvent_type::NONE);
    }
}

ret_t ProxyRuntime::step(void)
{
    if (prv_state_ == nullptr)
    {
        current_state_->action_on_entry();
    }
    if (!tlm_termination_requested_)
        current_state_->action_as_active();

    prv_state_ = current_state_;

    auto next_state_id = current_state_->get_state_type();
    if (tlm_termination_requested_ && next_state_id != +RuntimeState::type_t::ERROR)
    {
        next_state_id = (get_simulation_event_flags() & +SimulationEventFlags::ERROR)
                            ? +RuntimeState::type_t::ERROR
                            : +RuntimeState::type_t::END_OF_SIM;
    }
    else
        next_state_id = current_state_->next_state_logic();

    if (next_state_id != current_state_->get_state_type())
    {
        prv_state_->action_on_exit();
        current_state_ = state_map_.at(next_state_id).get();
        current_state_->action_on_entry();
    }

    if (tlm_termination_requested_ && current_state_->get_state_type() == +RuntimeState::type_t::END_OF_SIM)
        return RETURN::END_OF_SIM;

    switch (prv_state_->get_state_type())
    {
    case RuntimeState::type_t::END_OF_SIM:
        return RETURN::END_OF_SIM;
    case RuntimeState::type_t::ERROR:
        return RETURN::GENERIC_ERROR;
    default:
        break;
    }
    return RETURN::OK;
}

} // namespace runtime
} // namespace fivp
