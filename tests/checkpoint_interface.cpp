// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "multilevel/cv32_checkpoint.hpp"
#include <algorithm>
#include <cassert>
#include <iostream>

namespace
{
struct Bridge : sc_core::sc_module
{
    sc_core::sc_signal<sc_dt::sc_bv<32>, sc_core::SC_MANY_WRITERS> rdata{ "rdata" }, addr{ "addr" }, wdata{ "wdata" };
    sc_core::sc_signal<sc_dt::sc_bv<4>, sc_core::SC_MANY_WRITERS> be{ "be" };
    sc_core::sc_signal<bool, sc_core::SC_MANY_WRITERS> gnt{ "gnt" }, rvalid{ "rvalid" }, req{ "req" }, we{ "we" };
    explicit Bridge(sc_core::sc_module_name name)
        : sc_module(name)
    {
    }
};

struct Core : sc_core::sc_module
{
    Bridge instr_bridge_signals_{ "instruction" }, data_bridge_signals_{ "data" };
    bool feedback;
    unsigned feedback_count = 0;
    uint64_t feedback_delta = 0;

    SC_HAS_PROCESS(Core);
    Core(sc_core::sc_module_name name, bool enable_feedback)
        : sc_module(name)
        , feedback(enable_feedback)
    {
        SC_METHOD(grant_feedback);
        sensitive << instr_bridge_signals_.req << data_bridge_signals_.req;
        dont_initialize();
    }
    void grant_feedback()
    {
        if (!feedback)
            return;
        ++feedback_count;
        feedback_delta = sc_core::sc_delta_count();
        // A restored request can drive a different grant through the bridge.
        // The checkpoint grant must replace this after the two settling deltas.
        instr_bridge_signals_.gnt.write(false);
        data_bridge_signals_.gnt.write(false);
    }
};

struct Test : sc_core::sc_module
{
    Core source{ "source", false }, target{ "target", true }, reference{ "reference", true };
    bool complete = false;

    SC_HAS_PROCESS(Test);
    explicit Test(sc_core::sc_module_name name)
        : sc_module(name)
    {
        SC_THREAD(run);
    }

    static std::array<uint8_t, 31> golden()
    {
        std::array<uint8_t, 31> expected{ 0x44, 0x33, 0x22, 0x11, 1,    0,    0x88, 0x77, 0x66, 0x55, 0xcc,
                                          0xbb, 0xaa, 0x99, 1,    1,    0x00, 0xff, 0xee, 0xdd, 1,    0x0a,
                                          0x00, 0x00, 0x00, 0x40, 0x30, 0x20, 0x10, 1,    1 };
        const uint16_t endian_marker = 1;
        if (*reinterpret_cast<const uint8_t *>(&endian_marker) == 0)
        {
            // Existing files use native uint32_t byte order, not a wire format.
            for (const auto offset : { 0, 6, 10, 16, 21, 25 })
                std::reverse(expected.begin() + offset, expected.begin() + offset + 4);
        }
        return expected;
    }

    void restore_and_check(Core &core, const fivp::CV32CheckpointInterface &snapshot, unsigned leading_deltas)
    {
        const auto before = sc_core::sc_delta_count();
        const auto time = sc_core::sc_time_stamp();
        for (unsigned i = 0; i < leading_deltas; ++i)
            wait(sc_core::SC_ZERO_TIME);
        snapshot.restore(core, 42);
        assert(sc_core::sc_delta_count() == before + leading_deltas + 2);
        assert(sc_core::sc_time_stamp() == time);
        assert(core.feedback_count == 1);
        assert(core.feedback_delta == before + leading_deltas + 1);
        assert(core.instr_bridge_signals_.rdata.read().to_uint() == 0x11223344);
        assert(!core.instr_bridge_signals_.rvalid.read());
        assert(core.instr_bridge_signals_.addr.read().to_uint() == 0x55667788);
        assert(core.instr_bridge_signals_.req.read());
        assert(core.data_bridge_signals_.rdata.read().to_uint() == 0x99aabbcc);
        assert(core.data_bridge_signals_.rvalid.read());
        assert(core.data_bridge_signals_.addr.read().to_uint() == 0xddeeff00);
        assert(core.data_bridge_signals_.we.read());
        assert(core.data_bridge_signals_.be.read().to_uint() == 0xa);
        assert(core.data_bridge_signals_.wdata.read().to_uint() == 0x10203040);
        assert(core.data_bridge_signals_.req.read());

        // No trailing wait: checkpoint grant writes are pending on return.
        assert(!core.instr_bridge_signals_.gnt.read());
        assert(!core.data_bridge_signals_.gnt.read());
        wait(sc_core::SC_ZERO_TIME);
        assert(core.instr_bridge_signals_.gnt.read());
        assert(core.data_bridge_signals_.gnt.read());
        assert(fivp::CV32CheckpointInterface::capture(core, 42).bytes == snapshot.bytes);
    }

    void run()
    {
        source.instr_bridge_signals_.rdata.write(0x11223344);
        source.instr_bridge_signals_.gnt.write(true);
        source.instr_bridge_signals_.rvalid.write(false);
        source.instr_bridge_signals_.addr.write(0x55667788);
        source.instr_bridge_signals_.req.write(true);
        source.data_bridge_signals_.rdata.write(0x99aabbcc);
        source.data_bridge_signals_.gnt.write(true);
        source.data_bridge_signals_.rvalid.write(true);
        source.data_bridge_signals_.addr.write(0xddeeff00);
        source.data_bridge_signals_.we.write(true);
        source.data_bridge_signals_.be.write(0xa);
        source.data_bridge_signals_.wdata.write(0x10203040);
        source.data_bridge_signals_.req.write(true);
        wait(sc_core::SC_ZERO_TIME);

        const auto delta = sc_core::sc_delta_count();
        const auto snapshot = fivp::CV32CheckpointInterface::capture(source, 42);
        assert(snapshot.bytes == golden());
        assert(sc_core::sc_delta_count() == delta); // Capture does not schedule or advance.
        restore_and_check(target, snapshot, 0);
        restore_and_check(reference, snapshot, 2); // P's reference-only caller has two leading waits.

        // A zeroed record must clear previously restored signals as well.
        fivp::CV32CheckpointInterface empty;
        empty.restore(target, 43);
        wait(sc_core::SC_ZERO_TIME);
        assert(fivp::CV32CheckpointInterface::capture(target, 43).bytes == empty.bytes);
        complete = true;
        sc_core::sc_stop();
    }
};
} // namespace

int sc_main(int, char **)
{
    Test test("checkpoint_interface");
    sc_core::sc_start();
    assert(test.complete);
    std::cout << "Checkpoint interface bytes, grant feedback and delta timing preserved\n";
    return 0;
}
