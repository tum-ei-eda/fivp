// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "multilevel/cv32e40s_checkpoint.hpp"
#include <cassert>
#include <iostream>
#include <sstream>

namespace
{
struct Bridge
{
    sc_core::sc_signal<sc_dt::sc_bv<32>, sc_core::SC_MANY_WRITERS> rdata, addr, wdata;
    sc_core::sc_signal<sc_dt::sc_bv<4>, sc_core::SC_MANY_WRITERS> be;
    sc_core::sc_signal<bool, sc_core::SC_MANY_WRITERS> gnt, rvalid, req, we;
    sc_core::sc_signal<bool, sc_core::SC_MANY_WRITERS> reqpar, gntpar, rvalidpar, dbg, err;
    sc_core::sc_signal<sc_dt::sc_bv<12>, sc_core::SC_MANY_WRITERS> achk;
    sc_core::sc_signal<sc_dt::sc_bv<2>, sc_core::SC_MANY_WRITERS> memtype;
    sc_core::sc_signal<sc_dt::sc_bv<3>, sc_core::SC_MANY_WRITERS> prot;
    sc_core::sc_signal<sc_dt::sc_bv<5>, sc_core::SC_MANY_WRITERS> rchk;
};

struct Core : sc_core::sc_module
{
    Bridge instr_bridge_signals_, data_bridge_signals_;
    SC_HAS_PROCESS(Core);
    explicit Core(sc_core::sc_module_name name)
        : sc_module(name)
    {
        SC_METHOD(feedback);
        sensitive << instr_bridge_signals_.req << data_bridge_signals_.req;
        dont_initialize();
    }
    void feedback()
    {
        // Deliberately disagree with the saved grant. Both grant and parity
        // must be restored together after request feedback has settled.
        instr_bridge_signals_.gnt.write(false);
        instr_bridge_signals_.gntpar.write(true);
        data_bridge_signals_.gnt.write(false);
        data_bridge_signals_.gntpar.write(true);
    }
};

struct Test : sc_core::sc_module
{
    Core source{ "source" }, target{ "target" };
    bool complete = false;
    SC_HAS_PROCESS(Test);
    explicit Test(sc_core::sc_module_name name)
        : sc_module(name)
    {
        SC_THREAD(run);
    }

    static bool parse(std::string bytes)
    {
        std::istringstream stream(bytes);
        fivp::CV32E40SCheckpointInterface snapshot;
        return snapshot.read(stream);
    }

    void run()
    {
        for (auto *bus : { &source.instr_bridge_signals_, &source.data_bridge_signals_ })
        {
            bus->req.write(true);
            bus->reqpar.write(false);
            bus->rvalid.write(true);
            bus->rvalidpar.write(false);
            bus->addr.write(0x12345678);
            bus->rdata.write(0xabcdef01);
            bus->wdata.write(0x11223344);
            bus->we.write(true);
            bus->be.write(5);
            bus->achk.write(0xabc);
            bus->memtype.write(3);
            bus->prot.write(6);
            bus->dbg.write(true);
            bus->err.write(true);
            bus->rchk.write(0x15);
        }
        // Preserve inconsistent fault state too; never regenerate checksums.
        source.data_bridge_signals_.achk.write(0x123);
        source.data_bridge_signals_.rchk.write(0x0a);
        source.data_bridge_signals_.memtype.write(1);
        source.data_bridge_signals_.prot.write(2);
        source.data_bridge_signals_.reqpar.write(true);
        source.data_bridge_signals_.rvalidpar.write(true);
        wait(sc_core::SC_ZERO_TIME);
        wait(sc_core::SC_ZERO_TIME);
        source.instr_bridge_signals_.gnt.write(true);
        source.instr_bridge_signals_.gntpar.write(false);
        source.data_bridge_signals_.gnt.write(true);
        source.data_bridge_signals_.gntpar.write(false);
        wait(sc_core::SC_ZERO_TIME);
        const auto delta = sc_core::sc_delta_count();
        const auto snapshot = fivp::CV32E40SCheckpointInterface::capture(source, 42);
        assert(sc_core::sc_delta_count() == delta);
        assert(snapshot.valid());
        assert(snapshot.restore(target, 42));
        assert(sc_core::sc_delta_count() == delta + 2);
        assert(!target.instr_bridge_signals_.gnt.read());
        assert(target.instr_bridge_signals_.gntpar.read());
        wait(sc_core::SC_ZERO_TIME);
        for (auto *bus : { &target.instr_bridge_signals_, &target.data_bridge_signals_ })
        {
            assert(bus->gnt.read() && !bus->gntpar.read());
            assert(bus->dbg.read() && bus->err.read());
        }
        assert(target.instr_bridge_signals_.achk.read().to_uint() == 0xabc);
        assert(target.instr_bridge_signals_.rchk.read().to_uint() == 0x15);
        assert(target.instr_bridge_signals_.memtype.read().to_uint() == 3);
        assert(target.instr_bridge_signals_.prot.read().to_uint() == 6);
        assert(target.data_bridge_signals_.achk.read().to_uint() == 0x123);
        assert(target.data_bridge_signals_.rchk.read().to_uint() == 0x0a);
        assert(target.data_bridge_signals_.memtype.read().to_uint() == 1);
        assert(target.data_bridge_signals_.prot.read().to_uint() == 2);
        assert(!target.instr_bridge_signals_.reqpar.read());
        assert(!target.instr_bridge_signals_.rvalidpar.read());
        assert(target.data_bridge_signals_.reqpar.read());
        assert(target.data_bridge_signals_.rvalidpar.read());
        assert(fivp::CV32E40SCheckpointInterface::capture(target, 42).bytes == snapshot.bytes);
        const std::string serialized(reinterpret_cast<const char *>(snapshot.bytes.data()), snapshot.bytes.size());
        assert(parse(serialized));
        assert(!parse(std::string(31, '\0'))); // Legacy incomplete S record.
        assert(!parse(serialized.substr(0, serialized.size() - 1)));
        assert(!parse(serialized + '\0'));
        auto bad_magic = serialized;
        bad_magic[3] = '2';
        assert(!parse(bad_magic));
        fivp::CV32E40SCheckpointInterface invalid;
        assert(!invalid.restore(target, 43));
        assert(fivp::CV32E40SCheckpointInterface::capture(target, 43).bytes == snapshot.bytes);
        complete = true;
        sc_core::sc_stop();
    }
};
} // namespace

int sc_main(int, char **)
{
    Test test("checkpoint_interface_s");
    sc_core::sc_start();
    assert(test.complete);
    std::cout << "S OBI sidebands, grant/parity timing and incompatible-format rejection verified\n";
    return 0;
}
