// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "pf/plugin/rtltrace.hpp"
#include "proxyfabric.hpp"

#include <array>
#include <cassert>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

// Keep the real proxy fabric parked while its clock supplies trace timestamps.
namespace fivp::runtime
{
class IdleState final : public RuntimeState
{
  public:
    using RuntimeState::RuntimeState;
    type_t get_state_type() const override { return type_t::INIT; }
    type_t next_state_logic() override { return type_t::INIT; }
    void action_as_active() override { rt_->mux_wait_event_blocking(); }
    void action_on_entry() override {}
    void action_on_exit() override {}
};

std::map<RuntimeState_enum_t, std::unique_ptr<RuntimeState>> create_RuntimeStateFabric(ProxyRuntime const *rt)
{
    std::map<RuntimeState_enum_t, std::unique_ptr<RuntimeState>> result;
    result[RuntimeState::type_t::INIT] = std::make_unique<IdleState>(rt);
    return result;
}
} // namespace fivp::runtime

namespace
{
struct ClockRuntime final : fivp::runtime::ProxyRuntime
{
    sc_core::sc_time frequency{ 1, sc_core::SC_NS };
    FastForward_type mode{ FastForward_type::EVENT };
    mutable sc_core::sc_event parked;
    const sc_core::sc_time &get_frequency() const override { return frequency; }
    const FastForward_type &get_fast_forward_type() const override { return mode; }
    const sc_core::sc_time &get_fast_forward_time_until() const override { return sc_core::SC_ZERO_TIME; }
    FastForwardEvent_type fast_forward_wait_event_blocking() const override { return FastForwardEvent_type::DONE; }
    MuxEvent_type mux_wait_event_blocking(long long = -1) const override
    {
        sc_core::wait(parked);
        return MuxEvent_type::NONE;
    }
    MuxEvent_type mux_wait_event_nonblocking() const override { return MuxEvent_type::NONE; }
    void mux_event_notify(MuxEvent_type) const override {}
    bool cleanup_wait_blocking() const override { return true; }
    void stim_fi() const override {}
    void clock_spin(unsigned = 1) const override {}
    void prepare_iss() const override {}
    bool warm_up_postition_reached() const override { return false; }
    bool fault_injection_pending() const override { return false; }
    bool injection_postition_reached() const override { return false; }
    bool injection_success() const override { return false; }
    bool rtl_equal() const override { return false; }
    bool system_equal() const override { return false; }
    bool isa_equal() const override { return false; }
    bool wrap_up_with_ref() const override { return false; }
    bool wrap_up_with_error() const override { return false; }
    bool done() const override { return false; }
    uint64_t get_simulation_event_flags() const override { return 0; }
    fivp::runtime::ret_t reset() override { return fivp::runtime::OK; }
    MainSimulationReturn_type final() override { return MainSimulationReturn_type::OK; }
};

void capture(const std::string &signal, uint64_t value)
{
    vrtlfi::pi::SignalCapture::capture("core." + signal, value);
}

void drive(unsigned cycle)
{
    // The high bits exercise the adapter's signal masks; payloads stay nonzero
    // during reset so HDF5's reset handling is distinguishable from CSV's.
    capture("instr_addr_o", 0x1a1234567ULL);
    capture("instr_rdata_i", 0x289abcdefULL);
    capture("if.pc", 0x3c0010004ULL);
    capture("if.idata", 0x4deadbeefULL);
    capture("id.pc", 0x501020304ULL);
    capture("id.idata", 0x660708090ULL);
    capture("exc_cause", 0xff);
    capture("reset", cycle == 2 ? 3 : 2);
    const bool first = cycle == 0 || cycle == 2 || cycle == 5;
    const bool second = cycle == 3 || cycle == 5;
    for (const auto *signal : { "instr_req_o", "if.valid", "fence", "exc_irq", "exc_fetch", "exc_ebreak" })
        capture(signal, first ? 3 : 2);
    for (const auto *signal : { "instr_rvalid_i", "id.ready", "exc_pmp", "exc_ill_instr", "exc_ecall" })
        capture(signal, second ? 3 : 2);
    capture("alert_minor", cycle == 0 || cycle == 5 ? 3 : 2);
    capture("alert_major", cycle == 2 || cycle == 3 || cycle == 5 ? 3 : 2);
}

struct Driver final : sc_core::sc_module
{
    sc_core::sc_event sample;
    unsigned notifications{ 0 };
    SC_HAS_PROCESS(Driver);
    explicit Driver(sc_core::sc_module_name name)
        : sc_module(name)
    {
        SC_THREAD(run);
    }
    void run()
    {
        for (unsigned cycle = 1; cycle <= 9; ++cycle)
        {
            wait(1, sc_core::SC_NS);
            drive(cycle);
            sample.notify(sc_core::SC_ZERO_TIME);
            ++notifications;
        }
    }
};

void check_hdf5(const std::string &path)
{
    const std::array<const char *, 9> names{ "clock_cycle", "fe_addr", "fe_dat", "if_pc", "if_dat",
                                             "de_pc",       "de_dat",  "ecause", "eflags" };
    const std::array<size_t, 9> offsets{ 0, 8, 12, 16, 20, 24, 28, 32, 36 };
    H5::H5File file(path, H5F_ACC_RDONLY);
    assert(H5Lexists(file.getId(), "disabled", H5P_DEFAULT) == 0);
    auto dataset = file.openDataSet("trace/rtl");
    auto disk_type = dataset.getCompType();
    assert(disk_type.getSize() == 40 && disk_type.getNmembers() == 9);
    H5::CompType memory_type(size_t{ 40 });
    for (unsigned i = 0; i < names.size(); ++i)
    {
        const auto &integer = i == 0 ? H5::PredType::NATIVE_UINT64 : H5::PredType::NATIVE_UINT32;
        assert(disk_type.getMemberName(i) == names[i]);
        assert(disk_type.getMemberOffset(i) == offsets[i]);
        assert(H5Tequal(disk_type.getMemberDataType(i).getId(), integer.getId()) > 0);
        memory_type.insertMember(names[i], offsets[i], integer);
    }
    auto space = dataset.getSpace();
    hsize_t count = 0;
    assert(space.getSimpleExtentNdims() == 1);
    space.getSimpleExtentDims(&count);
    assert(count == 6);
    struct Row
    {
        uint64_t cycle;
        std::array<uint32_t, 8> values;
    };
    static_assert(sizeof(Row) == 40);
    std::array<Row, 6> rows{};
    dataset.read(rows.data(), memory_type);
    const std::array<uint64_t, 6> cycles{ 0, 2, 3, 5, 7, 8 };
#if defined(FIVP_TEST_CV32E40S)
    const std::array<uint32_t, 6> flags{ 0x4015002a, 0x8015002b, 0x802a0014, 0xc03f003e, 0, 0 };
#else
    const std::array<uint32_t, 6> flags{ 0x0015002a, 0x0015002a, 0x002a0014, 0x003f003e, 0, 0 };
#endif
    for (unsigned i = 0; i < rows.size(); ++i)
    {
        assert(rows[i].cycle == cycles[i]);
        assert((rows[i].values == std::array<uint32_t, 8>{ 0xa1234567, 0x89abcdef, 0xc0010004, 0xdeadbeef, 0x01020304,
                                                           0x60708090, 0x1f, flags[i] }));
    }
}

std::string expected_csv()
{
    const std::string header = "cycle,pre[addr],pre[data],if[pc],if[idata],de[pc],de[idata],ecause,event_flags\n\n";
    const std::string values = ",a1234567,89abcdef,c0010004,deadbeef,1020304,60708090,1f,";
#if defined(FIVP_TEST_CV32E40S)
    const std::array<const char *, 3> flags{ "4015002a", "802a0014", "c03f003e" };
#else
    const std::array<const char *, 3> flags{ "15002a", "2a0014", "3f003e" };
#endif
    // Preserve the existing reset row's missing comma and normal rows' lack of
    // newlines. Constructor-installed logger headers have an extra newline.
    return header + "0" + values + flags[0] + "20,0,0,0,0,0,0,0,1\n" + "3" + values + flags[1] + "5" + values +
           flags[2] + "7" + values + "0" + "8" + values + "0";
}
} // namespace

int sc_main(int argc, char **argv)
{
    assert(argc == 2);
    {
        H5::H5File create(argv[1], H5F_ACC_TRUNC);
    }
    ClockRuntime runtime;
    pf::ProxyFabric fabric(runtime, "fabric");
    Driver driver("driver");
    pf::util::Config config;
    for (const auto *name : { "csv", "h5" })
        config.set(std::string(name) + ".trace_ranges", "0:0;0x3:0x2;5:5;7:8;8:8");
    config.set("csv.logger", "stdout");
    RTLTrace csv("csv", &fabric, "core", config);
    H5_RTLTrace h5("h5", &fabric, "core", config, "", argv[1], "trace");
    RTLTrace disabled("disabled", &fabric, "core", config);
    H5_RTLTrace disabled_h5("disabled_h5", &fabric, "core", config, "", argv[1], "disabled");
    disabled.set_logger();
    assert(csv.has_segments() && h5.has_segments());
    assert(!disabled.has_segments() && !disabled_h5.has_segments());
    for (RTLTrace *trace : { &csv, static_cast<RTLTrace *>(&h5), &disabled, static_cast<RTLTrace *>(&disabled_h5) })
    {
        trace->add_sensitivity(driver.sample);
        assert(trace->init() == pf::plugin::Plugin::RET::OK);
        assert(trace->eval(0) == pf::plugin::Plugin::RET::OK);
    }
    drive(0);
    std::ostringstream output;
    auto *previous = std::cout.rdbuf(output.rdbuf());
    sc_core::sc_start(10, sc_core::SC_NS);
    disabled.sample();
    disabled_h5.sample();
    std::cout.rdbuf(previous);
    assert(driver.notifications == 9);
    assert(output.str() == expected_csv());
    assert(csv.final(10) == pf::plugin::Plugin::RET::OK);
    assert(h5.final(10) == pf::plugin::Plugin::RET::OK);
    assert(h5.flush() == 0 && disabled_h5.flush() == 0);
    check_hdf5(argv[1]);
    assert(h5.flush() == 0);
    check_hdf5(argv[1]);
    std::cout << "PASS RTL trace CSV, HDF5 schema/payload, ranges and SystemC scheduling\n";
    return 0;
}
