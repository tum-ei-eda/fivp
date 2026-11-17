// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "pf/plugin/runtime.hpp"

#include <systemc>
#include <cassert>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <list>
#include <memory>
#include <sstream>
#include <string>
#include <utility>

namespace
{

using Exit = RuntimeExitManager_Exception_type;
using Plugin = pf::plugin::Plugin;
constexpr auto maximum = std::numeric_limits<uint64_t>::max();

void capture(const std::string &signal, uint64_t value)
{
    vrtlfi::pi::SignalCapture::capture("test" + signal, value);
}

void observe(uint64_t data, uint64_t pc, bool valid = true, unsigned slot = 0, bool exception = false)
{
#if defined(FIVP_TEST_CVA6)
    const auto prefix = ".co[" + std::to_string(slot) + "]";
    capture(prefix + ".ex.tval", data);
    capture(prefix + ".pc", pc);
    capture(prefix + ".ack", valid);
    capture(prefix + ".except", exception);
#elif defined(FIVP_TEST_UQUINTUS)
    capture(".wb.idata", data);
    capture(".wb.pc", pc);
    capture(".wb.retire", valid);
    capture(".wb.exception", exception);
#else
    capture(".id.idata", data);
    capture(".id.pc", pc);
    capture(".id.is_decoding", valid);
#endif
}

struct Log : pf::util::LoggerBase
{
    std::string text;
    void log(const std::string &message) override { text += message; }
};

struct Fixture
{
    using Settings = std::initializer_list<std::pair<std::string, std::string>>;
    static pf::util::Config config(Settings settings)
    {
        pf::util::Config result;
        for (const auto &setting : settings)
            result.set("runtime." + setting.first, setting.second);
        result.set("other.max_cycles", 0);
        return result;
    }

    RuntimeManager monitor;
    std::shared_ptr<Log> log{ std::make_shared<Log>() };

    explicit Fixture(Settings settings = {})
        : monitor("runtime", nullptr, "test", config(settings))
    {
        observe(0, 0, false);
#if defined(FIVP_TEST_CVA6)
        observe(0, 0, false, 1);
#elif defined(FIVP_TEST_UQUINTUS)
        capture(".reset", 0);
#else
        capture(".id.is_illegal", 0);
        capture(".id.exc_ill_instr", 0);
#endif
#if defined(FIVP_TEST_CV32E40S)
        capture(".alert_major", 0);
        capture(".alert_minor", 0);
#endif
        monitor.set_logger(log);
    }

    void expect(Exit state, uint64_t cycle = 0)
    {
        assert(monitor.init() == Plugin::RET::OK);
        assert(monitor.get_state<Exit>() == +Exit::NONE);
        assert(monitor.eval(cycle) == (state == +Exit::NONE ? Plugin::RET::OK : Plugin::RET::EXCEPT));
        assert(monitor.get_state<Exit>() == state);
    }

    void expect_log(const std::string &message)
    {
#if defined(FIVP_TEST_CVA6) || defined(FIVP_TEST_UQUINTUS)
        assert(log->text.empty());
#else
        assert(log->text == message);
#endif
        log->text.clear();
    }
};

void configuration()
{
    RuntimeManager::RuntimeManagerConfig defaults;
    assert(defaults.get("mode").empty());
    assert(defaults.get<uint64_t>("break") == 0x00100073);
    assert(defaults.get<uint64_t>("max_cycles") == maximum);
    assert(defaults.get("break_idata").empty() && defaults.get("break_addrs").empty());
    Fixture basic;
    assert(basic.monitor.get_max_cycles() == maximum);
    assert(basic.monitor.get_exit_addresses().empty());
    observe(0x00100073, 0x00100073);
    basic.expect(Exit::NONE, maximum - 1);
    basic.expect(Exit::CLOCK_CYCLE_COUNTER, maximum);
    basic.expect_log("runtime (max. cycles except)\n");

    for (const auto *mode : { "", "cycle_count", "instruction_code", "unknown" })
    {
        Fixture ignored({ { "mode", mode }, { "break", "0x13" } });
        observe(0x13, 0x13);
        ignored.expect(Exit::NONE);
        assert(ignored.monitor.get_exit_addresses().empty());
    }
    Fixture instruction({ { "mode", "instruction_data" } });
    observe(0x00100073, 0);
    instruction.expect(Exit::INSTRUCTION_DATA_DECODE);

    Fixture lists({ { "mode", "program_count" },
                    { "break", "33" },
                    { "break_idata", ";0x13;;23;" },
                    { "break_addrs", ";0x20;;32;0x100000000;18446744073709551615;33;" } });
    assert((lists.monitor.get_exit_addresses() == std::list<uint64_t>{ 32, 32, 0x100000000ULL, maximum, 33, 33 }));
    for (uint64_t data : { 19, 23 })
    {
        observe(data, 0);
        lists.expect(Exit::INSTRUCTION_DATA_DECODE);
    }
    for (uint64_t pc : { 32, 33 })
    {
        observe(0, pc);
        lists.expect(Exit::PROGRAM_COUNTER_DECODE);
    }
    Fixture appended({ { "mode", "instruction_data" }, { "break", "0x13" }, { "break_idata", ";0x17;;23;" } });
    for (uint64_t data : { 19, 23 })
    {
        observe(data, 0);
        appended.expect(Exit::INSTRUCTION_DATA_DECODE);
    }
    Fixture wide({ { "break_idata", ";0x100000013;;4294967315;" }, { "break_addrs", ";;" } });
    observe(0x13, 0);
    wide.expect(Exit::NONE);
    assert(wide.monitor.get_exit_addresses().empty());
}

void priority_and_state()
{
    Fixture f({ { "max_cycles", "7" }, { "break_idata", "0x13" }, { "break_addrs", "0x40" } });
    assert(f.monitor.get_max_cycles() == 7);
    observe(0x13, 0x40);
    f.expect(Exit::INSTRUCTION_DATA_DECODE, 7);
    f.expect_log("runtime(IDATA except) id.idata:=0x00000013\n");
    observe(0, 0x40);
    f.expect(Exit::PROGRAM_COUNTER_DECODE, 7);
    f.expect_log("runtime (IADDR except) id.pc:=0x00000040\n");
    observe(0, 0);
    f.expect(Exit::NONE, 6);
    f.expect(Exit::CLOCK_CYCLE_COUNTER, 7);
    f.expect_log("runtime (max. cycles except)\n");
    assert(f.monitor.eval(6) == Plugin::RET::OK);
    assert(f.monitor.get_state<Exit>() == +Exit::CLOCK_CYCLE_COUNTER);
    assert(f.monitor.final(7) == Plugin::RET::OK);
    assert(f.monitor.get_state<Exit>() == +Exit::CLOCK_CYCLE_COUNTER);
    assert(f.log->text.empty());
    f.expect(Exit::NONE, 6);

    Fixture immediate({ { "max_cycles", "0" } });
    immediate.expect(Exit::CLOCK_CYCLE_COUNTER);
}

void core_observations()
{
#if defined(FIVP_TEST_CVA6)
    Fixture f({ { "max_cycles", "7" }, { "break_idata", "0x13" }, { "break_addrs", "0x100000040" } });
    observe(0x13, 0x100000040ULL, false);
    observe(0x13, 0x100000040ULL, false, 1);
    f.expect(Exit::NONE, 6);
    f.expect(Exit::CLOCK_CYCLE_COUNTER, 7);
    observe(0x13, 0, false, 0, true);
    f.expect(Exit::INSTRUCTION_DATA_DECODE);
    observe(0, 0, false);
    observe(0, 0x100000040ULL, false, 1, true);
    f.expect(Exit::PROGRAM_COUNTER_DECODE);
    observe(0x13, 0x100000040ULL, true, 1);
    f.expect(Exit::INSTRUCTION_DATA_DECODE, 7);
    observe(0, 0x100000040ULL, true, 1);
    f.expect(Exit::PROGRAM_COUNTER_DECODE, 7);
    // Slot order takes precedence over the breakpoint kind in the later slot.
    observe(0, 0x100000040ULL);
    observe(0x13, 0, true, 1);
    f.expect(Exit::PROGRAM_COUNTER_DECODE, 7);
    observe(0, 0, false, 1);
    observe(0, 0x40);
    f.expect(Exit::NONE);
    observe(0, 0x100000040ULL);
    f.expect(Exit::PROGRAM_COUNTER_DECODE);
    f.expect_log("");
#elif defined(FIVP_TEST_UQUINTUS)
    Fixture f({ { "max_cycles", "7" }, { "break_idata", "0x13" }, { "break_addrs", "0x40" } });
    observe(0x13, 0x40, false);
    capture(".if.idata", 0x13);
    capture(".if.pc", 0x40);
    capture(".if.valid", 1);
    capture(".id.idata", 0x13);
    capture(".id.pc", 0x40);
    capture(".id.valid", 1);
    capture(".trap.valid", 1);
    capture(".trap.pc", 0x40);
    f.expect(Exit::NONE, 6);
    f.expect(Exit::CLOCK_CYCLE_COUNTER, 7);
    observe(0x13, 0, false, 0, true);
    f.expect(Exit::INSTRUCTION_DATA_DECODE);
    observe(0, 0x40, false, 0, true);
    f.expect(Exit::PROGRAM_COUNTER_DECODE);
    capture(".reset", 1);
    f.expect(Exit::NONE, 6);
    f.expect(Exit::CLOCK_CYCLE_COUNTER, 7);
    capture(".reset", 0);
    observe(0x13, 0x40);
    f.expect(Exit::INSTRUCTION_DATA_DECODE, 7);
    observe(0, 0x40);
    f.expect(Exit::PROGRAM_COUNTER_DECODE, 7);
    f.expect_log("");
#else
    Fixture f({ { "max_cycles", "7" }, { "break_idata", "0x13" }, { "break_addrs", "0x40" } });
    observe(0x13, 0x40, false);
    f.expect(Exit::INSTRUCTION_DATA_DECODE);
    observe(0, 0x40, false);
    f.expect(Exit::PROGRAM_COUNTER_DECODE);
    observe(0, 0, false);
    capture(".id.is_illegal", 1);
    capture(".id.exc_ill_instr", 1);
    f.expect(Exit::NONE);
#if defined(FIVP_TEST_CV32E40S)
    capture(".alert_major", 1);
    capture(".alert_minor", 1);
    std::ostringstream alerts;
    auto *previous = std::cout.rdbuf(alerts.rdbuf());
    observe(0x13, 0x40, false);
    f.expect(Exit::INSTRUCTION_DATA_DECODE, 7);
    observe(0, 0x40, false);
    f.expect(Exit::PROGRAM_COUNTER_DECODE, 7);
    observe(0, 0, false);
    f.expect(Exit::CLOCK_CYCLE_COUNTER, 7);
    assert(alerts.str().empty());
    f.expect(Exit::DETECTABLE_UNRECOVERABLE_FAULT, 6);
    assert(alerts.str().find("Major Security Alert From Core") != std::string::npos);
    assert(alerts.str().find("Minor Security Alert From Core") == std::string::npos);
    alerts.str("");
    capture(".alert_major", 0);
    f.expect(Exit::DETECTABLE_UNRECOVERABLE_FAULT, 6);
    assert(alerts.str().find("Minor Security Alert From Core") != std::string::npos);
    std::cout.rdbuf(previous);
#endif
#endif
}

} // namespace

int sc_main(int, char **)
{
    configuration();
    priority_and_state();
    core_observations();
    std::cout << "PASS runtime monitor configuration, priority, state, logging and core observations\n";
    return 0;
}
