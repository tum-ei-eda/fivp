#include "plugin/tlmtrace.hpp"
#include <cassert>
#include <functional>
#include <iostream>
#include <sstream>

namespace fivp::runtime
{
class ProbeState final : public RuntimeState
{
    type_t state_;

  public:
    ProbeState(ProxyRuntime const *rt, type_t state)
        : RuntimeState(rt)
        , state_(state)
    {
    }
    type_t get_state_type() const override { return state_; }
    type_t next_state_logic() override { return state_ == +type_t::ERROR ? +type_t::END_OF_SIM : state_; }
    void action_as_active() override
    {
        if (state_ != +type_t::END_OF_SIM)
            rt_->mux_wait_event_blocking();
    }
    void action_on_entry() override
    {
        if (state_ == +type_t::ERROR)
            rt_->wrap_up_with_error();
    }
    void action_on_exit() override {}
};
std::map<RuntimeState_enum_t, std::unique_ptr<RuntimeState>> create_RuntimeStateFabric(ProxyRuntime const *rt)
{
    std::map<RuntimeState_enum_t, std::unique_ptr<RuntimeState>> result;
    for (auto state : { RuntimeState::type_t::INIT, RuntimeState::type_t::END_OF_SIM, RuntimeState::type_t::ERROR })
        result[state] = std::make_unique<ProbeState>(rt, state);
    return result;
}
} // namespace fivp::runtime
namespace vrtlfi::util
{
std::vector<std::string> split_inistring(const std::string &s, const std::string &delimiter)
{
    std::vector<std::string> out;
    size_t start = 0, next;
    while ((next = s.find(delimiter, start)) != std::string::npos)
    {
        out.push_back(s.substr(start, next - start));
        start = next + delimiter.size();
    }
    out.push_back(s.substr(start));
    return out;
}
} // namespace vrtlfi::util
struct ProbeRuntime final : fivp::runtime::ProxyRuntime
{
    mutable sc_core::sc_event event;
    sc_core::sc_time freq{ 1, sc_core::SC_NS };
    FastForward_type ff{ FastForward_type::EVENT };
    mutable bool finalized{ false };
    bool pending_error{ false };
    mutable bool entered_error{ false };
    const sc_core::sc_time &get_frequency() const override { return freq; }
    FastForward_type const &get_fast_forward_type() const override { return ff; }
    sc_core::sc_time const &get_fast_forward_time_until() const override { return sc_core::SC_ZERO_TIME; }
    FastForwardEvent_type fast_forward_wait_event_blocking() const override { return FastForwardEvent_type::DONE; }
    MuxEvent_type mux_wait_event_blocking(long long = -1) const override
    {
        sc_core::wait(event);
        return MuxEvent_type::NONE;
    }
    MuxEvent_type mux_wait_event_nonblocking() const override { return MuxEvent_type::NONE; }
    void mux_event_notify(MuxEvent_type) const override { event.notify(sc_core::SC_ZERO_TIME); }
    bool cleanup_wait_blocking() const override { return true; }
    void stim_fi() const override {}
    void clock_spin(unsigned int = 1) const override {}
    void prepare_iss() const override {}
    bool warm_up_postition_reached() const override { return false; }
    bool fault_injection_pending() const override { return false; }
    bool injection_postition_reached() const override { return false; }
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
        assert(entered_error == pending_error);
        assert(tlm_termination_requested());
        finalized = true;
        return pending_error ? +MainSimulationReturn_type::SIMULATION_ERROR : +MainSimulationReturn_type::OK;
    }
};
struct Memory final : sc_core::sc_module
{
    tlm_utils::simple_target_socket<Memory> socket{ "socket" };
    ProbeRuntime &runtime;
    unsigned calls{ 0 }, dmi_calls{ 0 };
    SC_HAS_PROCESS(Memory);
    Memory(sc_core::sc_module_name name, ProbeRuntime &rt)
        : sc_module(name)
        , runtime(rt)
    {
        socket.register_b_transport(this, &Memory::transport);
        socket.register_transport_dbg(this, &Memory::debug);
        socket.register_get_direct_mem_ptr(this, &Memory::dmi);
    }
    void transport(tlm::tlm_generic_payload &gp, sc_core::sc_time &)
    {
        assert(!runtime.tlm_termination_requested());
        ++calls;
        gp.set_address(0); // Check uses original initiator address, not translated address.
        gp.set_response_status(tlm::TLM_OK_RESPONSE);
        gp.set_dmi_allowed(true);
    }
    unsigned debug(tlm::tlm_generic_payload &gp) { return gp.get_data_length(); }
    bool dmi(tlm::tlm_generic_payload &, tlm::tlm_dmi &)
    {
        ++dmi_calls;
        return true;
    }
};
struct Driver final : sc_core::sc_module
{
    tlm_utils::simple_initiator_socket<Driver> socket{ "socket" };
    ProbeRuntime &runtime;
    Memory &memory;
    bool read, disabled;
    SC_HAS_PROCESS(Driver);
    Driver(sc_core::sc_module_name name, ProbeRuntime &rt, Memory &mem, bool r, bool no_ranges)
        : sc_module(name)
        , runtime(rt)
        , memory(mem)
        , read(r)
        , disabled(no_ranges)
    {
        SC_THREAD(run);
    }
    void transfer(uint64_t addr, unsigned len, bool should_stop)
    {
        unsigned char data[8]{};
        tlm::tlm_generic_payload gp;
        sc_core::sc_time delay = sc_core::SC_ZERO_TIME;
        gp.set_command(read ? tlm::TLM_READ_COMMAND : tlm::TLM_WRITE_COMMAND);
        gp.set_address(addr);
        gp.set_data_ptr(data);
        gp.set_data_length(len);
        gp.set_streaming_width(len);
        socket->b_transport(gp, delay);
        assert(runtime.tlm_termination_requested() == should_stop);
        assert(gp.is_dmi_allowed() == disabled);
    }
    void run()
    {
        sc_core::wait(1, sc_core::SC_NS);
        tlm::tlm_generic_payload gp;
        tlm::tlm_dmi dmi;
        gp.set_address(0x200);
        assert(socket->get_direct_mem_ptr(gp, dmi) == disabled);
        assert(memory.dmi_calls == (disabled ? 1u : 0u));
        transfer(0x300, 4, false); // Outside.
        transfer(0x202, 4, false); // Starts in range, crosses upper boundary.
        if (disabled)
        {
            transfer(0x203, 1, false);
            runtime.request_tlm_termination(); // End the probe without changing disabled TLM behavior.
        }
        else
        {
            transfer(read ? 0x100 : 0x203, read ? 4 : 1, true); // Reversed interval or inclusive endpoint.
        }
    }
};
int sc_main(int argc, char **argv)
{
    bool read = argc > 1 && std::string(argv[1]) == "read";
    bool disabled = argc > 1 && std::string(argv[1]) == "disabled";
    bool error = argc > 1 && std::string(argv[1]) == "error";
    ProbeRuntime runtime;
    runtime.pending_error = error;
    pf::ProxyFabric fabric(runtime, "fabric");
    pf::util::Config config;
    config.set("trace.terminate_ranges", disabled ? "" : "0x200:0x203;0x10f:0x100");
    if (read)
    {
        config.set("trace.logger", "stdout");
        config.set("trace.trace_ranges", "0x100:0x10f");
    }
    vrtlfi::plugin::TlmTrace<1> trace("trace", &fabric, config);
    Memory memory("memory", runtime);
    Driver driver("driver", runtime, memory, read, disabled);
    driver.socket.bind(trace.get_target_socket());
    trace.get_initiator_socket().bind(memory.socket);
    assert(trace.init() == pf::plugin::Plugin::OK);
    sc_core::sc_start(10, sc_core::SC_NS);
    assert(runtime.finalized);
    assert(memory.calls == 3);
    assert(trace.eval(0) == pf::plugin::Plugin::OK);
    std::cout << "PASS "
              << (error      ? "error"
                  : read     ? "read"
                  : disabled ? "disabled"
                             : "write")
              << (error ? " preserved ERROR" : " orderly END_OF_SIM") << "\n";
    return 0;
}
