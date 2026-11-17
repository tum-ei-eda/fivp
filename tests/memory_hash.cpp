#include "plugin/tlmtrace.hpp"
#include "plugin/h5_memory_dump_impl.hpp"
#include <cassert>
#include <array>
#include <functional>
#include <iostream>
#include <algorithm>

struct ProbeRuntime final : fivp::runtime::ProxyRuntime
{
    mutable sc_core::sc_event event;
    sc_core::sc_time freq{ 1, sc_core::SC_NS };
    FastForward_type ff{ FastForward_type::EVENT };
    mutable bool finalized{ false };
    std::function<void()> on_final;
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
        on_final();
        finalized = true;
        return pending_error ? +MainSimulationReturn_type::SIMULATION_ERROR : +MainSimulationReturn_type::OK;
    }
};

struct Memory final : sc_core::sc_module
{
    static constexpr uint64_t base = 0x100000000ULL;
    std::array<uint8_t, 8192> data{};
    tlm_utils::simple_target_socket<Memory> socket{ "socket" };
    unsigned debug_calls{ 0 }, dmi_calls{ 0 };
    Memory(sc_core::sc_module_name name)
        : sc_module(name)
    {
        for (size_t i = 0; i < data.size(); ++i)
            data[i] = static_cast<uint8_t>(i * 13 + 7);
        socket.register_b_transport(this, &Memory::transport);
        socket.register_transport_dbg(this, &Memory::debug);
        socket.register_get_direct_mem_ptr(this, &Memory::dmi);
    }
    void transport(tlm::tlm_generic_payload &gp, sc_core::sc_time &)
    {
        assert(gp.is_write());
        const auto offset = gp.get_address() - base;
        assert(offset + gp.get_data_length() <= data.size());
        std::copy_n(gp.get_data_ptr(), gp.get_data_length(), data.begin() + offset);
        gp.set_address(offset);
        gp.set_response_status(tlm::TLM_OK_RESPONSE);
    }
    unsigned debug(tlm::tlm_generic_payload &gp)
    {
        ++debug_calls;
        assert(gp.is_read());
        const auto offset = gp.get_address() - base;
        if (gp.get_address() < base || offset >= data.size())
            return 0;
        const unsigned count = std::min<size_t>(gp.get_data_length(), data.size() - offset);
        std::copy_n(data.begin() + offset, count, gp.get_data_ptr());
        gp.set_address(offset);
        return count;
    }
    bool dmi(tlm::tlm_generic_payload &, tlm::tlm_dmi &)
    {
        ++dmi_calls;
        return false;
    }
};
struct Driver final : sc_core::sc_module
{
    tlm_utils::simple_initiator_socket<Driver> socket{ "socket" };
    SC_HAS_PROCESS(Driver);
    Driver(sc_core::sc_module_name name)
        : sc_module(name)
    {
        SC_THREAD(run);
    }
    void run()
    {
        wait(1, sc_core::SC_NS);
        tlm::tlm_generic_payload gp;
        tlm::tlm_dmi dmi;
        gp.set_address(Memory::base);
        assert(!socket->get_direct_mem_ptr(gp, dmi));
        uint8_t value = 0xA5;
        gp.set_command(tlm::TLM_WRITE_COMMAND);
        gp.set_address(Memory::base + 0x201);
        gp.set_data_ptr(&value);
        gp.set_data_length(1);
        gp.set_streaming_width(1);
        sc_core::sc_time delay = sc_core::SC_ZERO_TIME;
        socket->b_transport(gp, delay);
    }
};
int sc_main(int argc, char **argv)
{
    assert(argc == 2);
    {
        H5::H5File create(argv[1], H5F_ACC_TRUNC);
    }
    ProbeRuntime runtime;
    pf::ProxyFabric fabric(runtime, "fabric");
    pf::util::Config cfg;
    cfg.set("trace.terminate_ranges", "0x100000201:0x100000201");
    vrtlfi::plugin::TlmTrace<1> trace("trace", &fabric, cfg);
    Memory memory("memory");
    Driver driver("driver");
    driver.socket.bind(trace.get_target_socket());
    trace.get_initiator_socket().bind(memory.socket);
    fivp::util::IntervalList<size_t>::segments_t ranges{ { Memory::base + 3, Memory::base + 4099 },
                                                         { Memory::base + 8191, Memory::base + 8191 } };
    H5_MemoryHash<decltype(trace)> hash(trace, ranges, "", argv[1], "case");
    runtime.on_final = [&] { assert(hash.flush() == 0); };
    sc_core::sc_start(10, sc_core::SC_NS);
    assert(runtime.finalized && memory.dmi_calls == 0 && memory.debug_calls == 3);
    auto rows = hash.h5_handler_.read_multiple(0, 2);
    auto expected_hash = [](auto first, auto last)
    {
        size_t seed = 0;
        for (; first != last; ++first)
            boost::hash_combine(seed, *first);
        return seed;
    };
    assert(rows.size() == 2);
    assert(rows[0].start_ == ranges[0].start_ && rows[0].end_ == ranges[0].end_);
    assert(rows[0].hash_value_ == expected_hash(memory.data.begin() + 3, memory.data.begin() + 4100));
    assert(rows[1].hash_value_ == expected_hash(memory.data.end() - 1, memory.data.end()));
    fivp::util::IntervalList<size_t>::segments_t invalid{ { Memory::base + 8191, Memory::base + 8192 } };
    H5_MemoryHash<decltype(trace)> bad(trace, invalid, "", argv[1], "incomplete");
    assert(bad.flush() != 0);
    std::cout << "PASS memory hash after TLM termination: translated RV64 address, chunk boundary, inclusive last "
                 "byte, short-read failure\n";
    return 0;
}
