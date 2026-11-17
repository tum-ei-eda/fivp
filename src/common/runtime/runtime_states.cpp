// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file runtime_states.cpp
/// @date 2023-01-02
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "runtime/runtime_states.hpp"
#include "runtime/runtime.hpp"
#include <systemc>
#include <stdio.h>

#include "etiss-sc/utils/xreport.hpp"
#include <stdexcept>

#include "util/logging.hpp"
using namespace fivp::util::logging;

#ifdef PERF_MEASUREMENT
#include "util/performance.hpp"
extern fivp::util::Performance_Measurements_Handler &__PERF__;
#endif

namespace fivp
{
namespace runtime
{

std::map<RuntimeState_enum_t, std::unique_ptr<RuntimeState>> create_RuntimeStateFabric(ProxyRuntime const *rt)
{
    std::map<RuntimeState_enum_t, std::unique_ptr<RuntimeState>> ret_;

    ret_[RuntimeState::type_t::INIT] = std::make_unique<Init_RuntimeState>(rt);
    ret_[RuntimeState::type_t::END_OF_SIM] = std::make_unique<EndOfSimulation_RuntimeState>(rt);
    ret_[RuntimeState::type_t::FAST_FORWARD] = std::make_unique<FastForward_RuntimeState>(rt);
    ret_[RuntimeState::type_t::WARMUP] = std::make_unique<WarmUp_RuntimeState>(rt);
    ret_[RuntimeState::type_t::INJECTION] = std::make_unique<Injection_RuntimeState>(rt);
    ret_[RuntimeState::type_t::COOLDOWN] = std::make_unique<CoolDown_RuntimeState>(rt);
    ret_[RuntimeState::type_t::FIN_ISS] = std::make_unique<FinishOnISS_RuntimeState>(rt);
    ret_[RuntimeState::type_t::FIN_RTL] = std::make_unique<FinishOnRTL_RuntimeState>(rt);
    ret_[RuntimeState::type_t::FIN_REF] = std::make_unique<FinishAsReference_RuntimeState>(rt);
    ret_[RuntimeState::type_t::ERROR] = std::make_unique<Error_RuntimeState>(rt);

    return std::move(ret_);
}
/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// INIT state
RuntimeState::type_t Init_RuntimeState::next_state_logic(void)
{
    return RuntimeState::type_t::FAST_FORWARD;
}
void Init_RuntimeState::action_as_active(void) {}

/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// EOS state
void EndOfSimulation_RuntimeState::action_on_entry(void)
{
    util::logging::LOG_INFO("> ", name(), " enter");
#ifdef PERF_MEASUREMENT
    __PERF__.cooldown().stop();
#endif
}
RuntimeState::type_t EndOfSimulation_RuntimeState::next_state_logic(void)
{
    return this->get_state_type();
}
void EndOfSimulation_RuntimeState::action_as_active(void) {}
/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// FAST_FORWARD state
RuntimeState::type_t FastForward_RuntimeState::next_state_logic(void)
{
    if (rt_->warm_up_postition_reached())
    {
        if (rt_->fault_injection_pending())
            return RuntimeState::type_t::WARMUP;
        else
            return RuntimeState::type_t::COOLDOWN;
    }
    else
    {
        if (event_ == +MuxEvent_type::CPU_FASTFORWARD_DONE)
        {
            return RuntimeState::type_t::WARMUP;
        }
        else if (event_ == +MuxEvent_type::CHECKPOINT_REFERENCE_RUN_START)
        {
            return RuntimeState::type_t::FIN_RTL;
        }
        else
        {
            return RuntimeState::type_t::ERROR;
        }
    }
    return this->get_state_type();
}

void FastForward_RuntimeState::action_as_active(void)
{
    // make sure we are at SC_ZERO_TIME
    auto time_stamp = sc_core::sc_time_stamp();
    if (time_stamp != sc_core::SC_ZERO_TIME)
    {
        std::stringstream ss;
        ss << time_stamp;
        LOG_ERROR("FastForward_RuntimeState entered at non-zero simulation time! [", ss.str(), "]");
    }

    switch (rt_->get_fast_forward_type())
    {
    case FastForward_type::TIME_UNTIL:
    {
        event_ = rt_->mux_wait_event_blocking(); // non-blocking wait for event
    }
    break;
    case FastForward_type::EVENT:
    {
        // FastForwardEvent_type event{FastForwardEvent_type::UNDEF};
        event_ = rt_->mux_wait_event_blocking(); // blocking wait for event
        switch (event_)
        {
        case MuxEvent_type::ISS_CPU_TERMINATE:
        {
            LOG_ERROR("FastForward_RuntimeState wait for event triggered an Error!");
        }
        break;
        case MuxEvent_type::ISS_CPU_FINISHED:
        {
            LOG_ERROR("FastForward_RuntimeState wait for event received a finished ISS_CPU. Most likely fast "
                      "forward condition+callback was not met!");
        }
        break;
        case MuxEvent_type::CPU_FASTFORWARD_DONE:
        {
            LOG_INFO("FastForward_RuntimeState wait for Event successful.");
        }
        break;
        default:
            LOG_INFO("FastForward_RuntimeState wait for Event: unknown event [", event_._to_string(), "]");
        }
    }
    break;
    default:
        sc_core::wait(); // not specified, wait for a sensitive event (there usually are none).
    }
}
void FastForward_RuntimeState::action_on_entry(void)
{
#ifdef PERF_MEASUREMENT
    __PERF__.fastforward();
    LOG_INFO("> ", name(), " enter");
#endif
}
void FastForward_RuntimeState::action_on_exit(void)
{
#ifdef PERF_MEASUREMENT
    __PERF__.fastforward().stop();
#endif
    LOG_INFO("< ", name(), " leave");
}
/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// WARMUP state
RuntimeState::type_t WarmUp_RuntimeState::next_state_logic(void)
{
    // All negative events are terminal failures, including direct-RTL trigger
    // errors. A coincident injection-position indication must not hide them.
    if (types::is_error(event_))
        return RuntimeState::type_t::ERROR;
    if (rt_->injection_postition_reached())
    {
        return RuntimeState::type_t::INJECTION;
    }
    else
    {
        if (event_ == +MuxEvent_type::WARMUP_TIMEOUT_ERROR)
        {
            return RuntimeState::type_t::ERROR;
        }
        else if (event_ == +MuxEvent_type::WARMUP_DONE || event_ == +MuxEvent_type::MUX_SWITCH_DOWN_DONE)
        {
            return RuntimeState::type_t::INJECTION;
        }
    }
    return this->get_state_type();
}
void WarmUp_RuntimeState::action_on_entry(void)
{
#ifdef PERF_MEASUREMENT
    __PERF__.warmup();
#endif
    LOG_INFO("> ", name(), " exit");
    rt_->stim_fi();
}
void WarmUp_RuntimeState::action_as_active(void)
{
    rt_->clock_spin();
    rt_->stim_fi();

    event_ = rt_->mux_wait_event_nonblocking(); // non-blocking wait for event
    switch (event_)
    {
    case MuxEvent_type::NONE:
        break;
    case MuxEvent_type::WARMUP_GENERIC_ERROR:
        [[fallthrough]];
    case MuxEvent_type::FAULT_INJECT_ERROR:
        [[fallthrough]];
    case MuxEvent_type::WARMUP_TIMEOUT_ERROR:
    {
        LOG_ERROR("WarmUp_RuntimeState wait for event triggered an Error!");
    }
    break;
    case MuxEvent_type::MUX_SWITCH_DOWN_DONE:
        [[fallthrough]];
    case MuxEvent_type::WARMUP_DONE:
    {
        LOG_INFO("WarmUp_RuntimeState wait for Event successful.");
    }
    break;
    default:
        LOG_ERROR("WarmUp_RuntimeState wait for Event: unknown event [", event_._to_string(), "]");
    }
}
/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// INJECTION state
void Injection_RuntimeState::action_on_exit(void)
{
    LOG_INFO("< ", name(), " exit");
#ifdef PERF_MEASUREMENT
    __PERF__.warmup().stop();
#endif
}
RuntimeState::type_t Injection_RuntimeState::next_state_logic(void)
{
    if (event_ == +MuxEvent_type::FAULT_INJECT_ERROR || event_ == +MuxEvent_type::FAULT_INJECT_TIMEOUT_ERROR)
    {
        return RuntimeState::type_t::ERROR;
    }
    else if (event_ == +MuxEvent_type::FAULT_INJECT_DONE)
    {
        return RuntimeState::type_t::COOLDOWN;
    }
    return this->get_state_type();
}
void Injection_RuntimeState::action_as_active(void)
{
    // execute compare logic and algorithms via runtime
    // the fault is successful if the diff returns a correct FI on the given target
    rt_->clock_spin();
    rt_->stim_fi();

    event_ = rt_->mux_wait_event_nonblocking(); // non-blocking wait for event
    switch (event_)
    {
    case MuxEvent_type::NONE:
        break;
    case MuxEvent_type::FAULT_INJECT_TIMEOUT_ERROR:
        [[fallthrough]];
    case MuxEvent_type::FAULT_INJECT_ERROR:
    {
        LOG_ERROR("Injection_RuntimeState wait for event triggered an Error!");
    }
    break;
    case MuxEvent_type::FAULT_INJECT_DONE:
    {
        LOG_INFO("Injection_RuntimeState wait for Event successful.");
    }
    break;
    default:
        LOG_ERROR("Injection_RuntimeState wait for Event: unknown event [", event_._to_string(), "]");
    }
}
void CoolDown_RuntimeState::action_on_entry(void)
{
#ifdef PERF_MEASUREMENT
    __PERF__.testconverge();
#endif
    LOG_INFO("> ", name(), " enter");
}
void CoolDown_RuntimeState::action_on_exit(void)
{
#ifdef PERF_MEASUREMENT
    __PERF__.testconverge().stop();
    __PERF__.cooldown();
#endif
    LOG_INFO("< ", name(), " exit");
}
/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// COOLDOWN state
RuntimeState::type_t CoolDown_RuntimeState::next_state_logic(void)
{
    switch (event_)
    {
    case MuxEvent_type::CONVERGE_ISS:
        return RuntimeState::type_t::FIN_ISS;
        break;
    case MuxEvent_type::CONVERGE_TERMINATE_TIMEOUT:
        [[fallthrough]];
    case MuxEvent_type::CONVERGE_TERMINATE_EXIT:
        return RuntimeState::type_t::END_OF_SIM;
        break;
    case MuxEvent_type::CONVERGE_RTL:
        return RuntimeState::type_t::FIN_RTL;
        break;
    case MuxEvent_type::CONVERGE_MASK_REFERENCE:
        [[fallthrough]];
    case MuxEvent_type::CONVERGE_DHASH_HIT:
        [[fallthrough]];
    case MuxEvent_type::CONVERGE_REFERENCE:
        return RuntimeState::type_t::FIN_REF;
        break;
    case MuxEvent_type::CONVERGE_ERROR:
        return RuntimeState::type_t::ERROR;
        break;
    case MuxEvent_type::PREPARE_SWITCHUP_PIPELINESTALLED:
        [[fallthrough]];
    case MuxEvent_type::PREPARE_SWITCHUP_TIMEOUT_ERROR:
        return RuntimeState::type_t::FIN_RTL;
        break;
    }
    return this->get_state_type();
}

void CoolDown_RuntimeState::action_as_active(void)
{
    // we need to stimulate clock cycles here
    rt_->clock_spin();

    event_ = rt_->mux_wait_event_nonblocking(); // non-blocking wait for event
    switch (event_)
    {
    case MuxEvent_type::NONE:
        break;
    case MuxEvent_type::CONVERGE_ERROR:
    {
        LOG_ERROR("CoolDown_RuntimeState wait for event triggered an Error!");
    }
    break;
    case MuxEvent_type::CONVERGE_TERMINATE_TIMEOUT:
        [[fallthrough]];
    case MuxEvent_type::CONVERGE_TERMINATE_EXIT:
        [[fallthrough]];
    case MuxEvent_type::CONVERGE_ISS:
        [[fallthrough]];
    case MuxEvent_type::CONVERGE_RTL:
        [[fallthrough]];
    case MuxEvent_type::CONVERGE_MASK_REFERENCE:
        [[fallthrough]];
    case MuxEvent_type::CONVERGE_DHASH_HIT:
        [[fallthrough]];
    case MuxEvent_type::CONVERGE_REFERENCE:
    {
        LOG_INFO("CoolDown_RuntimeState wait for Event successful.");
    }
    break;
    default:
        LOG_INFO("CoolDown_RuntimeState wait for Event: unknown event [", event_._to_string(), "]");
    }
}
/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// FIN_ISS state
RuntimeState::type_t FinishOnISS_RuntimeState::next_state_logic(void)
{
    if (event_ == +MuxEvent_type::ISS_CPU_FINISHED || event_ == +MuxEvent_type::ISS_CPU_TERMINATE ||
        event_ == +MuxEvent_type::ISS_CPU_MEMORY_INTERFACE_STUCK)
    {
        return RuntimeState::type_t::END_OF_SIM;
    }
    return this->get_state_type();
}
void FinishOnISS_RuntimeState::action_as_active(void)
{
    event_ = rt_->mux_wait_event_blocking(); // blocking wait for event
    switch (event_)
    {
    case MuxEvent_type::ISS_CPU_FINISHED:
        [[fallthrough]];
    case MuxEvent_type::ISS_CPU_TERMINATE:
    {
        LOG_INFO("FinishOnISS_RuntimeState successfully notified by ISS of completion!");
    }
    break;
    case MuxEvent_type::ISS_CPU_MEMORY_INTERFACE_STUCK:
    {
        LOG_INFO("FinishOnISS_RuntimeState notified by ISS of stuck memory interface!");
    }
    break;
    default:
        LOG_INFO("FinishOnISS_RuntimeState wait for Event: unknown event [", event_._to_string(), "]");
    }
}
void FinishOnISS_RuntimeState::action_on_entry(void)
{
    LOG_INFO("> ", name(), " enter");
    rt_->prepare_iss();
}
/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// FIN_RTL state
RuntimeState::type_t FinishOnRTL_RuntimeState::next_state_logic(void)
{
    if (event_ == +MuxEvent_type::CHECKPOINT_REFERENCE_RUN_ERROR ||
        event_ == +MuxEvent_type::CHECKPOINT_REFERENCE_RUN_TIMEOUT_ERROR)
    {
        return RuntimeState::type_t::ERROR;
    }
    else if (event_ == +MuxEvent_type::CHECKPOINT_REFERENCE_RUN_DONE)
    {
        return RuntimeState::type_t::END_OF_SIM;
    }

    if (rt_->done())
    {
        return RuntimeState::type_t::END_OF_SIM;
    }
    return this->get_state_type();
}
void FinishOnRTL_RuntimeState::action_as_active(void)
{
    rt_->clock_spin();
    event_ = rt_->mux_wait_event_nonblocking();

    switch (event_)
    {
    case MuxEvent_type::NONE:
        break;
    case MuxEvent_type::CHECKPOINT_REFERENCE_RUN_ERROR:
        [[fallthrough]];
    case MuxEvent_type::CHECKPOINT_REFERENCE_RUN_TIMEOUT_ERROR:
        LOG_ERROR("FinishOnRTL_RuntimeState wait for event triggered an Error!");
        break;
    case MuxEvent_type::CHECKPOINT_REFERENCE_RUN_DONE:
        LOG_INFO("FinishOnRTL_RuntimeState wait for Event successful.");
        break;
    default:
        LOG_INFO("FinishOnRTL_RuntimeState wait for Event: ignoring event [", event_._to_string(), "]");
        break;
    }
}
/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// FIN_REF state
RuntimeState::type_t FinishAsReference_RuntimeState::next_state_logic(void)
{
    return RuntimeState::type_t::END_OF_SIM;
}
void FinishAsReference_RuntimeState::action_as_active(void) {}
void FinishAsReference_RuntimeState::action_on_entry(void)
{
    LOG_INFO("> ", name(), " enter");
    rt_->wrap_up_with_ref();
}
/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// FIN_REF state
RuntimeState::type_t Error_RuntimeState::next_state_logic(void)
{
    return RuntimeState::type_t::END_OF_SIM;
}
void Error_RuntimeState::action_as_active(void) {}
void Error_RuntimeState::action_on_entry(void)
{
#ifdef PERF_MEASUREMENT
    __PERF__.cooldown().stop();
#endif
    LOG_INFO("> ", name(), " enter");
    rt_->wrap_up_with_error();
}

} // namespace runtime
} // namespace fivp
