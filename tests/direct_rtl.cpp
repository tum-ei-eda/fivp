// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "multilevel/direct_rtl.hpp"

#include <systemc>
#include <array>
#include <cassert>
#include <deque>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <vector>

namespace
{

struct Observation
{
    MuxEvent_type event;
    uint64_t flags;
    unsigned finishes;
};

struct ProbeCore
{
    bool stopped{ false };
    RuntimeExitManager_type exit{ RuntimeExitManager_type::CONTINUE };
    mutable uint64_t flags{ 0 };
    mutable std::vector<Observation> events;
    unsigned finishes{ 0 };

    bool done() const { return stopped; }
    RuntimeExitManager_type check_runtime_exit() const { return exit; }
    void set_simulation_event_flag(SimulationEventFlags flag) const { flags |= flag._to_integral(); }
    void mux_event_notify(MuxEvent_type event) const { events.push_back({ event, flags, finishes }); }
};

struct ProbeInjector
{
    FaultInjection_Status status{ FaultInjection_Status::SCHEDULED };
    FaultInjection_Status const &get_injection_status() const { return status; }
};

struct Fixture
{
    ProbeCore core;
    ProbeInjector injector;
    unsigned waits{ 0 };
    unsigned verifications{ 0 };
    std::function<void()> finish_action;

    void run(bool reference, std::function<bool()> next_cycle, MuxEvent_type result = MuxEvent_type::FAULT_INJECT_DONE)
    {
        fivp::detail::run_direct_rtl(
            core, injector, reference,
            [&]
            {
                ++waits;
                return next_cycle();
            },
            [&](ProbeInjector const &fi)
            {
                assert(&fi == &injector);
                assert(fi.status == +FaultInjection_Status::ARMED);
                assert(core.events.back().event == +MuxEvent_type::WARMUP_DONE);
                ++verifications;
                if (result == +MuxEvent_type::FAULT_INJECT_DONE)
                {
                    injector.status = FaultInjection_Status::INJECTED;
                    core.set_simulation_event_flag(SimulationEventFlags::FAULT_INJECTION_SUCCESSFUL);
                }
                return result;
            },
            [&]
            {
                assert(core.events.back().event == +MuxEvent_type::FAULT_INJECT_DONE);
                assert(!(core.flags & +SimulationEventFlags::FINISHED_RTL));
                ++core.finishes;
                if (finish_action)
                    finish_action();
            });
    }

    void expect(std::initializer_list<MuxEvent_type> expected) const
    {
        assert(core.events.size() == expected.size());
        size_t index = 0;
        for (auto event : expected)
            assert(core.events[index++].event == +event);
    }

    void expect_no_injection() const
    {
        assert(verifications == 0);
        assert(core.finishes == 0);
        assert(!(core.flags & +SimulationEventFlags::FAULT_INJECTION_SUCCESSFUL));
    }
};

bool unexpected_wait()
{
    assert(false && "This route must not wait for another clock");
    return false;
}

struct DirectRtlTest : sc_core::sc_module
{
    SC_HAS_PROCESS(DirectRtlTest);

    sc_core::sc_event response_available;
    std::array<std::deque<int>, 2> responses;
    unsigned cleanup_wakeups{ 0 };
    bool finished{ false };

    explicit DirectRtlTest(sc_core::sc_module_name name)
        : sc_module(name)
    {
        SC_THREAD(observe_cleanup);
        SC_THREAD(run);
    }

    void observe_cleanup()
    {
        while (true)
        {
            wait(response_available);
            assert(responses[0].empty());
            assert(responses[1].empty());
            ++cleanup_wakeups;
        }
    }

    void reference_routes()
    {
        // A requested reference run bypasses even an injector already in error.
        // An undefined injector selects the same route without reference mode.
        for (bool reference : { true, false })
        {
            Fixture fixture;
            fixture.injector.status = reference ? +FaultInjection_Status::GENERIC_ERROR : +FaultInjection_Status::UNDEF;
            fixture.core.flags = +SimulationEventFlags::FINISHED_TLM_RANGE;
            fixture.run(reference, unexpected_wait);
            fixture.expect({ MuxEvent_type::CHECKPOINT_REFERENCE_RUN_START });
            fixture.expect_no_injection();
            assert(fixture.waits == 0);
            assert(fixture.core.events.front().flags == (uint64_t(+SimulationEventFlags::FINISHED_TLM_RANGE) |
                                                         uint64_t(+SimulationEventFlags::FINISHED_RTL)));
            assert(fixture.core.events.front().finishes == 0);
        }
    }

    void successful_injection(bool delayed)
    {
        Fixture fixture;
        if (!delayed)
            fixture.injector.status = FaultInjection_Status::ARMED;
        fixture.run(false,
                    [&]
                    {
                        assert(delayed);
                        assert(fixture.waits <= 2);
                        wait(1, sc_core::SC_NS);
                        if (fixture.waits == 2)
                            fixture.injector.status = FaultInjection_Status::ARMED;
                        return true;
                    });
        fixture.expect({ MuxEvent_type::CPU_FASTFORWARD_DONE, MuxEvent_type::WARMUP_DONE,
                         MuxEvent_type::FAULT_INJECT_DONE, MuxEvent_type::CONVERGE_RTL });
        assert(fixture.waits == (delayed ? 2U : 0U));
        assert(fixture.verifications == 1);
        assert(fixture.core.finishes == 1);
        assert(fixture.core.events[0].flags == 0);
        assert(fixture.core.events[1].flags == 0);
        assert(fixture.core.events[2].flags == uint64_t(+SimulationEventFlags::FAULT_INJECTION_SUCCESSFUL));
        assert(fixture.core.events[2].finishes == 0);
        assert(fixture.core.events[3].flags == (uint64_t(+SimulationEventFlags::FAULT_INJECTION_SUCCESSFUL) |
                                                uint64_t(+SimulationEventFlags::FINISHED_RTL)));
        assert(fixture.core.events[3].finishes == 1);
    }

    void prearm_failure(bool timeout, bool coincident_arm)
    {
        Fixture fixture;
        fixture.run(false,
                    [&]
                    {
                        assert(fixture.waits == 1);
                        wait(1, sc_core::SC_NS);
                        fixture.core.stopped = true;
                        fixture.core.exit = timeout ? +RuntimeExitManager_type::BREAK_TIME_OUT
                                                    : +RuntimeExitManager_type::BREAK_EXIT_CONDITION_MET;
                        if (coincident_arm)
                            fixture.injector.status = FaultInjection_Status::ARMED;
                        return true;
                    });
        fixture.expect({ MuxEvent_type::CPU_FASTFORWARD_DONE,
                         timeout ? +MuxEvent_type::WARMUP_TIMEOUT_ERROR : +MuxEvent_type::WARMUP_GENERIC_ERROR });
        fixture.expect_no_injection();
        assert(fixture.core.events.back().flags ==
               uint64_t(timeout ? +SimulationEventFlags::ERROR_FAULT_INJECTION_WARMUP_TIMEOUT
                                : +SimulationEventFlags::ERROR_FAULT_INJECTION));
        assert(!(fixture.core.flags & +SimulationEventFlags::FINISHED_RTL));
    }

    void injector_error(bool delayed)
    {
        Fixture fixture;
        if (!delayed)
            fixture.injector.status = FaultInjection_Status::GENERIC_ERROR;
        fixture.run(false,
                    [&]
                    {
                        assert(delayed && fixture.waits == 1);
                        wait(1, sc_core::SC_NS);
                        fixture.injector.status = FaultInjection_Status::GENERIC_ERROR;
                        return true;
                    });
        fixture.expect({ MuxEvent_type::CPU_FASTFORWARD_DONE, MuxEvent_type::WARMUP_GENERIC_ERROR });
        fixture.expect_no_injection();
        assert(fixture.waits == (delayed ? 1U : 0U));
        assert(fixture.core.events.back().flags == uint64_t(+SimulationEventFlags::ERROR_FAULT_INJECTION));
    }

    void cancelled_wait()
    {
        Fixture fixture;
        fixture.run(false,
                    [&]
                    {
                        assert(fixture.waits == 1);
                        wait(sc_core::SC_ZERO_TIME);
                        // Synchronization cancellation wins even if this wakeup
                        // also reports both an armed injector and program exit.
                        fixture.injector.status = FaultInjection_Status::ARMED;
                        fixture.core.stopped = true;
                        fixture.core.exit = RuntimeExitManager_type::BREAK_TIME_OUT;
                        return false;
                    });
        fixture.expect({ MuxEvent_type::CPU_FASTFORWARD_DONE });
        fixture.expect_no_injection();
        assert(fixture.core.flags == 0);
    }

    void failed_verification(MuxEvent_type result)
    {
        Fixture fixture;
        fixture.injector.status = FaultInjection_Status::ARMED;
        fixture.run(false, unexpected_wait, result);
        fixture.expect({ MuxEvent_type::CPU_FASTFORWARD_DONE, MuxEvent_type::WARMUP_DONE, result });
        assert(fixture.verifications == 1);
        assert(fixture.core.finishes == 0);
        assert(fixture.core.flags == 0);
    }

    void cleanup_hook()
    {
        Fixture fixture;
        fixture.injector.status = FaultInjection_Status::ARMED;
        responses[0].push_back(1);
        responses[1].push_back(2);
        fixture.finish_action = [&]
        {
            // Model the CVA6 adapter's replay cleanup. The lifecycle must call
            // this hook before announcing convergence, and only after success.
            responses[0].clear();
            responses[1].clear();
            response_available.notify(sc_core::SC_ZERO_TIME);
        };
        fixture.run(false, unexpected_wait);
        assert(fixture.core.events.back().event == +MuxEvent_type::CONVERGE_RTL);
        assert(fixture.core.events.back().finishes == 1);
        assert(responses[0].empty() && responses[1].empty());
        // Advance time so the deferred replay wakeup has necessarily run;
        // do not depend on same-delta process scheduling order.
        wait(1, sc_core::SC_NS);
        assert(cleanup_wakeups == 1);
    }

    void run()
    {
        reference_routes();
        successful_injection(false);
        successful_injection(true);
        for (bool timeout : { false, true })
            for (bool coincident_arm : { false, true })
                prearm_failure(timeout, coincident_arm);
        injector_error(false);
        injector_error(true);
        cancelled_wait();
        failed_verification(MuxEvent_type::FAULT_INJECT_ERROR);
        failed_verification(MuxEvent_type::FAULT_INJECT_TIMEOUT_ERROR);
        cleanup_hook();
        finished = true;
        sc_core::sc_stop();
    }
};

} // namespace

int sc_main(int, char **)
{
    DirectRtlTest test("direct_rtl_test");
    sc_core::sc_start(100, sc_core::SC_NS);
    assert(test.finished);
    std::cout << "PASS direct RTL lifecycle ordering, failures, cancellation and cleanup hook\n";
    return 0;
}
