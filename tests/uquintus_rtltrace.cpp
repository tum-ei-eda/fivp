// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "pf/plugin/rtltrace.hpp"
#include "proxyfabric.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <iostream>
#include <sstream>
#include <stdexcept>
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

// Each signal value is sampled through the production capture masks.
void drive(unsigned cycle)
{
    capture("reset", 0);
    capture("priv_lvl", 7);
    capture("wb.retire", cycle == 8 || cycle == 9 ? 3 : 2);
    capture("wb.exception", 0);
    capture("trap.valid", 0);
    capture("trap.pc", 0x12345678);
    capture("trap.cause", 0xabcdef01);
    capture("trap.tval", 0x87654321);
    const std::array<const char *, 5> stages{ "if", "id", "ex", "mem", "wb" };
    for (unsigned i = 0; i < stages.size(); ++i)
    {
        const std::string name = stages[i];
        capture(name + ".pc", 0x100000900ULL + i * 4);
        capture(name + ".idata", 0x200000013ULL + i * 0x100);
        capture(name + ".valid", 2);
    }
    switch (cycle)
    {
    case 1: // An invalid matching bus must not enable PC tracing.
        capture("if.pc", 0x100);
        break;
    case 2:
    case 3: // Keep repeated samples while the matching instruction stalls.
        capture("if.pc", 0x100);
        capture("if.valid", 3);
        break;
    case 4:
        capture("id.pc", 0x100);
        capture("id.valid", 3);
        break;
    case 5:
        capture("ex.pc", 0x104);
        capture("ex.valid", 3);
        break;
    case 6:
        capture("mem.pc", 0x108);
        capture("mem.valid", 3);
        break;
    case 7: // Valid WB is retained even before retirement.
    case 8:
        capture("wb.pc", 0x108);
        capture("wb.valid", 3);
        break;
    case 9: // Retirement cannot make an invalid WB bus a PC match.
        capture("wb.pc", 0x108);
        break;
    case 10:
        capture("if.pc", 0x200);
        capture("if.valid", 3);
        break;
    case 11:
        capture("ex.pc", 0x10c);
        capture("ex.valid", 3);
        break;
    case 12:
        capture("id.pc", 0x100);
        break;
    }
}

struct Driver final : sc_core::sc_module
{
    sc_core::sc_event sample;
    SC_HAS_PROCESS(Driver);
    explicit Driver(sc_core::sc_module_name name)
        : sc_module(name)
    {
        SC_THREAD(run);
    }
    void run()
    {
        for (unsigned cycle = 1; cycle <= 12; ++cycle)
        {
            wait(1, sc_core::SC_NS);
            drive(cycle);
            sample.notify(sc_core::SC_ZERO_TIME);
        }
    }
};

struct Row
{
    uint64_t cycle;
    std::array<uint32_t, 5> pc, data;
    uint32_t trap_pc, trap_cause, trap_tval, flags;
    uint8_t privilege;
};

const std::array<std::array<uint32_t, 5>, 13> expected_pcs{ { { 0x900, 0x904, 0x908, 0x90c, 0x910 },
                                                              { 0x100, 0x904, 0x908, 0x90c, 0x910 },
                                                              { 0x100, 0x904, 0x908, 0x90c, 0x910 },
                                                              { 0x100, 0x904, 0x908, 0x90c, 0x910 },
                                                              { 0x900, 0x100, 0x908, 0x90c, 0x910 },
                                                              { 0x900, 0x904, 0x104, 0x90c, 0x910 },
                                                              { 0x900, 0x904, 0x908, 0x108, 0x910 },
                                                              { 0x900, 0x904, 0x908, 0x90c, 0x108 },
                                                              { 0x900, 0x904, 0x908, 0x90c, 0x108 },
                                                              { 0x900, 0x904, 0x908, 0x90c, 0x108 },
                                                              { 0x200, 0x904, 0x908, 0x90c, 0x910 },
                                                              { 0x900, 0x904, 0x10c, 0x90c, 0x910 },
                                                              { 0x900, 0x100, 0x908, 0x90c, 0x910 } } };
const std::array<uint32_t, 13> expected_flags{ 0, 0, 2, 2, 4, 8, 16, 32, 96, 64, 2, 8, 0 };
const std::array<uint32_t, 5> expected_data{ 0x13, 0x113, 0x213, 0x313, 0x413 };
const std::vector<unsigned> pc_cycles{ 2, 3, 4, 5, 6, 7, 8, 10 };

void check_hdf5(const std::string &path, const std::string &group, const std::vector<unsigned> &cycles)
{
    const std::array<const char *, 16> names{ "clock_cycle", "if_pc",     "if_data",     "id_pc",
                                              "id_data",     "ex_pc",     "ex_data",     "mem_pc",
                                              "mem_data",    "wb_pc",     "wb_data",     "trap_pc",
                                              "trap_cause",  "trap_tval", "event_flags", "privilege" };
    const std::array<size_t, 16> offsets{ 0, 8, 28, 12, 32, 16, 36, 20, 40, 24, 44, 48, 52, 56, 60, 64 };
    H5::H5File file(path, H5F_ACC_RDONLY);
    assert(H5Lexists(file.getId(), "disabled", H5P_DEFAULT) == 0);
    auto dataset = file.openDataSet(group + "/rtl");
    auto disk_type = dataset.getCompType();
    assert(disk_type.getSize() == sizeof(Row) && disk_type.getNmembers() == names.size());
    H5::CompType memory_type(sizeof(Row));
    for (unsigned i = 0; i < names.size(); ++i)
    {
        const auto &integer = i == 0    ? H5::PredType::NATIVE_UINT64
                              : i == 15 ? H5::PredType::NATIVE_UINT8
                                        : H5::PredType::NATIVE_UINT32;
        assert(disk_type.getMemberName(i) == names[i]);
        assert(disk_type.getMemberOffset(i) == offsets[i]);
        assert(H5Tequal(disk_type.getMemberDataType(i).getId(), integer.getId()) > 0);
        memory_type.insertMember(names[i], offsets[i], integer);
    }
    auto space = dataset.getSpace();
    hsize_t count = 0;
    assert(space.getSimpleExtentNdims() == 1);
    space.getSimpleExtentDims(&count);
    assert(count == cycles.size());
    std::vector<Row> rows(count);
    dataset.read(rows.data(), memory_type);
    for (unsigned i = 0; i < rows.size(); ++i)
    {
        const auto &row = rows[i];
        assert(row.cycle == cycles[i]);
        assert(row.pc == expected_pcs[cycles[i]] && row.data == expected_data);
        assert(row.trap_pc == 0x12345678 && row.trap_cause == 0xabcdef01 && row.trap_tval == 0x87654321);
        assert(row.flags == expected_flags[cycles[i]] && row.privilege == 3);
    }
}

std::string expected_csv()
{
    std::ostringstream output;
    output << "clock_cycle,if_pc,if_data,id_pc,id_data,ex_pc,ex_data,mem_pc,mem_data,"
              "wb_pc,wb_data,trap_pc,trap_cause,trap_tval,event_flags,privilege\n\n";
    for (const auto cycle : pc_cycles)
    {
        output << std::dec << cycle << std::hex;
        for (unsigned i = 0; i < 5; ++i)
            output << ",0x" << expected_pcs[cycle][i] << ",0x" << expected_data[i];
        output << ",0x12345678,0xabcdef01,0x87654321,0x" << expected_flags[cycle] << ",3";
    }
    return output.str();
}

void check_invalid_ranges(pf::ProxyFabric &fabric)
{
    unsigned i = 0;
    for (const auto *value : { "1", "1:2:3", "1:", ":2", "1:2;", ";1:2", "-1:2", "+1:2", "0x100000000:2",
                               "4294967296:2", "1x:2", "no:2", "0x:2", " 1:2" })
    {
        const std::string name = "invalid" + std::to_string(i++);
        pf::util::Config config;
        config.set(name + ".pc_ranges", value);
        bool rejected = false;
        try
        {
            RTLTrace invalid(name.c_str(), &fabric, "core", config);
        }
        catch (const std::invalid_argument &error)
        {
            rejected = std::string(error.what()).find("pc_ranges") != std::string::npos;
        }
        assert(rejected);
    }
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
    check_invalid_ranges(fabric);
    pf::util::Config config;
    for (const auto *name : { "csv", "pc", "both" })
        config.set(std::string(name) + ".pc_ranges", "0x108:0x100;512:512;0X100:0X100");
    config.set("both.trace_ranges", "3:7");
    config.set("cycles.trace_ranges", "1:1;7:5;12:12");
    config.set("csv.logger", "stdout");
    RTLTrace csv("csv", &fabric, "core", config);
    H5_RTLTrace pc("pc", &fabric, "core", config, "", argv[1], "pc");
    H5_RTLTrace both("both", &fabric, "core", config, "", argv[1], "both");
    H5_RTLTrace cycles("cycles", &fabric, "core", config, "", argv[1], "cycles");
    H5_RTLTrace disabled("disabled", &fabric, "core", config, "", argv[1], "disabled");
    assert(csv.has_segments() && pc.has_segments() && both.has_segments() && cycles.has_segments());
    assert(!disabled.has_segments());
    for (RTLTrace *trace : { &csv, static_cast<RTLTrace *>(&pc), static_cast<RTLTrace *>(&both),
                             static_cast<RTLTrace *>(&cycles), static_cast<RTLTrace *>(&disabled) })
        trace->add_sensitivity(driver.sample);
    drive(0);
    std::ostringstream output;
    auto *previous = std::cout.rdbuf(output.rdbuf());
    sc_core::sc_start(13, sc_core::SC_NS);
    disabled.sample();
    std::cout.rdbuf(previous);
    assert(output.str() == expected_csv());
    assert(pc.flush() == 0 && both.flush() == 0 && cycles.flush() == 0 && disabled.flush() == 0);
    check_hdf5(argv[1], "pc", pc_cycles);
    check_hdf5(argv[1], "both", { 3, 4, 5, 6, 7 });
    check_hdf5(argv[1], "cycles", { 1, 5, 6, 7, 12 });
    assert(pc.flush() == 0);
    check_hdf5(argv[1], "pc", pc_cycles);
    std::cout << "PASS Uquintus RTL PC/cycle filtering, valid stages, stalls, retirement, CSV/HDF5 and config errors\n";
    return 0;
}
