// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "vp/mif2tlm_bridge.h"
#include "tlm_utils/simple_target_socket.h"
#include <cassert>
#include <iostream>

using namespace sc_core;

struct Bench : sc_module
{
    SC_HAS_PROCESS(Bench);
    sc_clock clk{ "clk", 10, SC_NS };
    sc_signal<bool> resetn{ "resetn" };
    UquintusMemorySignals bus;
    UquintusMemoryBridge bridge{ "bridge" };
    tlm_utils::simple_target_socket<Bench> memory{ "memory" };
    uint32_t word = 0xaabbccdd;
    unsigned transactions = 0;
    bool response_error = false, finished = false;
    sc_time latency = SC_ZERO_TIME;

    explicit Bench(sc_module_name name)
        : sc_module(name)
    {
        bus.connect(bridge);
        bridge.clk(clk);
        bridge.resetn(resetn);
        bridge.socket_.bind(memory);
        memory.register_b_transport(this, &Bench::transport);
        SC_THREAD(run);
    }

    void transport(tlm::tlm_generic_payload &gp, sc_time &delay)
    {
        ++transactions;
        assert(gp.get_address() == 0x100);
        assert(gp.get_data_length() == 4 && gp.get_streaming_width() == 4);
        assert(!gp.is_dmi_allowed());
        for (unsigned i = 0; i < 4; ++i)
        {
            const bool enabled = !gp.get_byte_enable_ptr() || gp.get_byte_enable_ptr()[i] == TLM_BYTE_ENABLED;
            if (!enabled)
                continue;
            if (gp.is_write())
                word = (word & ~(0xffU << (8 * i))) | (uint32_t(gp.get_data_ptr()[i]) << (8 * i));
            else
                gp.get_data_ptr()[i] = (word >> (8 * i)) & 0xff;
        }
        delay += latency;
        gp.set_response_status(response_error ? tlm::TLM_ADDRESS_ERROR_RESPONSE : tlm::TLM_OK_RESPONSE);
    }

    void settle()
    {
        wait(SC_ZERO_TIME);
        wait(SC_ZERO_TIME);
        wait(SC_ZERO_TIME);
    }

    uint32_t transfer(bool write, uint32_t data, unsigned lanes, bool error = false)
    {
        wait(clk.negedge_event());
        bus.req.write(true);
        bus.we.write(write);
        bus.addr.write(0x100);
        bus.wdata.write(data);
        bus.be.write(lanes);
        settle();
        assert(bus.gnt.read());
        const auto previous = transactions;
        wait(clk.posedge_event());
        const auto accepted = sc_time_stamp();
        settle();
        assert(transactions == previous + 1);
        assert(!bus.gnt.read());
        // Hold the request until its response to verify busy backpressure.
        while (!bus.rvalid.read())
        {
            assert(!bus.gnt.read());
            assert(sc_time_stamp() - accepted < sc_time(100, SC_NS));
            wait(clk.negedge_event());
            settle();
        }
        assert(sc_time_stamp() - accepted >= latency);
        assert(bus.err.read() == error);
        const auto result = bus.rdata.read().to_uint();
        bus.req.write(false);
        wait(clk.posedge_event());
        settle();
        assert(!bus.rvalid.read());
        assert(transactions == previous + 1);
        return result;
    }

    void run()
    {
        resetn.write(false);
        bus.req.write(true);
        bus.be.write(15);
        wait(1, SC_NS);
        assert(!bus.gnt.read() && !bus.rvalid.read() && transactions == 0);
        bus.req.write(false);
        wait(clk.negedge_event());
        resetn.write(true);
        assert(transfer(false, 0, 15) == 0xaabbccdd);
        transfer(true, 0x11223344, 5);
        assert(word == 0xaa22cc44);
        latency = sc_time(25, SC_NS);
        assert(transfer(false, 0, 15) == 0xaa22cc44);
        response_error = true;
        assert(transfer(false, 0, 15, true) == 0);
        transfer(true, 0, 15, true);
        response_error = false;

        // Reset during annotated delay cancels the response and releases grant.
        wait(clk.negedge_event());
        bus.req.write(true);
        bus.we.write(false);
        settle();
        const auto previous = transactions;
        wait(clk.posedge_event());
        settle();
        assert(transactions == previous + 1);
        wait(1, SC_NS);
        resetn.write(false);
        bus.req.write(false);
        settle();
        assert(!bus.gnt.read() && !bus.rvalid.read());
        wait(40, SC_NS);
        assert(!bus.rvalid.read() && transactions == previous + 1);
        resetn.write(true);
        latency = SC_ZERO_TIME;
        assert(transfer(false, 0, 15) == word);
        // Capture a store after its side effect but before its delayed response.
        // Restoring the bridge must preserve the outstanding reply without
        // issuing another store (or repeating a peripheral side effect).
        latency = sc_time(25, SC_NS);
        wait(clk.negedge_event());
        bus.req.write(true);
        bus.we.write(true);
        bus.wdata.write(0x12345678);
        bus.be.write(15);
        settle();
        wait(clk.posedge_event());
        settle();
        const auto committed = transactions;
        assert(word == 0x12345678);
        wait(5, SC_NS);
        auto checkpoint = bridge.snapshot();
        assert(checkpoint[0] == 1 && checkpoint[3] == sc_time(20, SC_NS).value());
        resetn.write(false);
        bus.req.write(false);
        settle();
        wait(30, SC_NS);
        resetn.write(true);
        bridge.restore(checkpoint);
        settle();
        assert(!bus.rvalid.read() && transactions == committed);
        wait(19, SC_NS);
        settle();
        assert(!bus.rvalid.read());
        wait(1, SC_NS);
        settle();
        assert(bus.rvalid.read() && transactions == committed && word == 0x12345678);
        auto response = bridge.snapshot();
        assert(response[0] == 2);
        resetn.write(false);
        settle();
        resetn.write(true);
        bridge.restore(response);
        settle();
        assert(bus.rvalid.read() && transactions == committed);
        wait(clk.posedge_event());
        settle();
        assert(!bus.rvalid.read() && transactions == committed);
        bool rejected = false;
        try
        {
            bridge.restore({ 3, 0, 0, 0 });
        }
        catch (const std::runtime_error &)
        {
            rejected = true;
        }
        assert(rejected);
        finished = true;
        sc_stop();
    }
};

int sc_main(int, char **)
{
    Bench bench("bench");
    sc_start(1000, SC_NS);
    assert(bench.finished);
    std::cout << "Uquintus memory bridge passes handshake, latency, byte lanes, errors and reset\n";
    return 0;
}
