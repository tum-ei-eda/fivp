// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#ifndef FIVP_MULTILEVEL_DIRECT_RTL_HPP
#define FIVP_MULTILEVEL_DIRECT_RTL_HPP

#include "util/types.hpp"

namespace fivp::detail
{

// Shared cold-RTL lifecycle. The caller owns SystemC process registration and
// signal wiring. A cancelled wait must return false, even if the same wakeup
// also changes the injector or runtime state. finish_rtl performs any backend
// cleanup before the completion flag and event become observable.
template <typename Runtime, typename Injector, typename Wait, typename Verify, typename Finish>
void run_direct_rtl(Runtime const &runtime, Injector const &fi, bool reference_run, Wait &&wait_next_cycle,
                    Verify &&verify_fault, Finish &&finish_rtl)
{
    if (reference_run || fi.get_injection_status() == +FaultInjection_Status::UNDEF)
    {
        runtime.set_simulation_event_flag(SimulationEventFlags::FINISHED_RTL);
        // This existing event enters direct-RTL completion; it does not claim
        // that a checkpoint has been constructed.
        runtime.mux_event_notify(MuxEvent_type::CHECKPOINT_REFERENCE_RUN_START);
        return;
    }
    runtime.mux_event_notify(MuxEvent_type::CPU_FASTFORWARD_DONE);
    while (!runtime.done() && fi.get_injection_status() != +FaultInjection_Status::ARMED)
    {
        if (fi.get_injection_status() == +FaultInjection_Status::GENERIC_ERROR)
        {
            runtime.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
            runtime.mux_event_notify(MuxEvent_type::WARMUP_GENERIC_ERROR);
            return;
        }
        if (!wait_next_cycle())
            return;
    }
    if (runtime.done())
    {
        // Wake WARMUP when the program exits or times out before injection.
        const bool timed_out = runtime.check_runtime_exit() == +RuntimeExitManager_type::BREAK_TIME_OUT;
        runtime.set_simulation_event_flag(timed_out ? +SimulationEventFlags::ERROR_FAULT_INJECTION_WARMUP_TIMEOUT
                                                    : +SimulationEventFlags::ERROR_FAULT_INJECTION);
        runtime.mux_event_notify(timed_out ? +MuxEvent_type::WARMUP_TIMEOUT_ERROR
                                           : +MuxEvent_type::WARMUP_GENERIC_ERROR);
        return;
    }
    runtime.mux_event_notify(MuxEvent_type::WARMUP_DONE);
    const auto result = verify_fault(fi);
    runtime.mux_event_notify(result);
    if (result != +MuxEvent_type::FAULT_INJECT_DONE)
        return;
    finish_rtl();
    runtime.set_simulation_event_flag(SimulationEventFlags::FINISHED_RTL);
    runtime.mux_event_notify(MuxEvent_type::CONVERGE_RTL);
}

} // namespace fivp::detail

#endif
