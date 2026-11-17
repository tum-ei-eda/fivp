#include "proxyfabric.hpp"
#include "runtime/runtime.hpp"
#include <cassert>
#include <iostream>
#include <queue>

struct ProbeRuntime final : fivp::runtime::ProxyRuntime
{
    mutable sc_core::sc_event event;
    sc_core::sc_time freq{ 1, sc_core::SC_NS };
    FastForward_type ff{ FastForward_type::EVENT };
    mutable bool finalized{ false };
    mutable std::queue<MuxEvent_type> queue;
    mutable unsigned clocks{ 0 };
    MuxEvent_type abort_event{ MuxEvent_type::WARMUP_TIMEOUT_ERROR };
    bool coincide{ false };
    bool pending_error{ false };
    mutable bool entered_error{ false };
    const sc_core::sc_time &get_frequency() const override { return freq; }
    FastForward_type const &get_fast_forward_type() const override { return ff; }
    sc_core::sc_time const &get_fast_forward_time_until() const override { return sc_core::SC_ZERO_TIME; }
    FastForwardEvent_type fast_forward_wait_event_blocking() const override { return FastForwardEvent_type::DONE; }
    MuxEvent_type mux_wait_event_blocking(long long = -1) const override
    {
        if (queue.empty())
            sc_core::wait(event);
        return mux_wait_event_nonblocking();
    }
    MuxEvent_type mux_wait_event_nonblocking() const override
    {
        if (queue.empty())
            return MuxEvent_type::NONE;
        auto value = queue.front();
        queue.pop();
        return value;
    }
    void mux_event_notify(MuxEvent_type value) const override
    {
        queue.push(value);
        event.notify(sc_core::SC_ZERO_TIME);
    }
    bool cleanup_wait_blocking() const override { return true; }
    void stim_fi() const override {}
    void clock_spin(unsigned int = 1) const override
    {
        sc_core::wait(freq);
        if (++clocks == 2)
            mux_event_notify(abort_event);
        assert(clocks < 4);
    }
    void prepare_iss() const override {}
    bool warm_up_postition_reached() const override { return false; }
    bool fault_injection_pending() const override { return false; }
    bool injection_postition_reached() const override { return coincide && clocks >= 2; }
    bool injection_success() const override { return false; }
    bool rtl_equal() const override { return false; }
    bool system_equal() const override { return false; }
    bool isa_equal() const override { return false; }
    bool wrap_up_with_ref() const override { return false; }
    bool wrap_up_with_error() const override
    {
        entered_error = true;
        return true;
    }
    bool done() const override { return tlm_termination_requested(); }
    uint64_t get_simulation_event_flags() const override
    {
        return (tlm_termination_requested() ? uint64_t(+SimulationEventFlags::FINISHED_TLM_RANGE) : uint64_t{ 0 }) |
               (pending_error ? uint64_t(+SimulationEventFlags::ERROR_UNKNOWN_CPU_MUX_ERROR) : uint64_t{ 0 });
    }
    fivp::runtime::ret_t reset() override { return fivp::runtime::OK; }
    MainSimulationReturn_type final() override
    {
        assert(get_current_state() == +fivp::runtime::RuntimeState::type_t::END_OF_SIM);
        assert(entered_error);
        assert(clocks == 2);
        finalized = true;
        return MainSimulationReturn_type::SIMULATION_ERROR;
    }
};

int sc_main(int argc, char **argv)
{
    ProbeRuntime runtime;
    pf::ProxyFabric fabric(runtime, "fabric");
    runtime.pending_error = true;
    const std::string mode = argc > 1 ? argv[1] : "timeout";
    if (mode == "generic")
        runtime.abort_event = MuxEvent_type::WARMUP_GENERIC_ERROR;
    if (mode == "fault")
        runtime.abort_event = MuxEvent_type::FAULT_INJECT_ERROR;
    runtime.coincide = argc > 2;
    runtime.mux_event_notify(MuxEvent_type::CPU_FASTFORWARD_DONE);
    sc_core::sc_start(10, sc_core::SC_NS);
    assert(runtime.finalized);
    std::cout << "PASS warmup " << mode << " failure reaches END_OF_SIM"
              << (runtime.coincide ? " despite coincident position" : "") << "\n";
    return 0;
}
