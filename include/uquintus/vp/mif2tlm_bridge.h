// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#ifndef FIVP_UQUINTUS_MIF2TLM_BRIDGE_H
#define FIVP_UQUINTUS_MIF2TLM_BRIDGE_H

#include <systemc>
#include <array>
#include "tlm_utils/simple_initiator_socket.h"

// Uquintus transfers aligned 32-bit words with byte lanes. Keep one accepted
// request outstanding and return a response for both reads and writes, including
// errors. No DMI or posted writes: a FENCE may acknowledge immediately once the
// core has consumed all earlier data responses.
class UquintusMemoryBridge : public sc_core::sc_module
{
  public:
    SC_HAS_PROCESS(UquintusMemoryBridge);
    sc_core::sc_in<bool> clk{ "clk" }, resetn{ "resetn" };
    sc_core::sc_in<bool> req{ "req" }, we{ "we" };
    sc_core::sc_in<sc_dt::sc_bv<32>> addr{ "addr" }, wdata{ "wdata" };
    sc_core::sc_in<sc_dt::sc_bv<4>> be{ "be" };
    sc_core::sc_out<bool> gnt{ "gnt" }, rvalid{ "rvalid" }, err{ "err" };
    sc_core::sc_out<sc_dt::sc_bv<32>> rdata{ "rdata" };
    tlm_utils::simple_initiator_socket<UquintusMemoryBridge> socket_{ "socket" };

    explicit UquintusMemoryBridge(sc_core::sc_module_name name)
        : sc_module(name)
    {
        SC_METHOD(grant);
        sensitive << req << resetn << busy_;
        SC_THREAD(transport);
    }

  private:
    sc_core::sc_signal<bool> busy_{ "busy" };
    void grant() { gnt.write(resetn.read() && req.read() && !busy_.read()); }

    void transport()
    {
        rvalid.write(false);
        err.write(false);
        rdata.write(0);
        while (true)
        {
            wait(clk.posedge_event() | resetn.negedge_event());
            if (!resetn.read())
            {
                rvalid.write(false);
                err.write(false);
                busy_.write(false);
                continue;
            }
            if (!req.read() || !gnt.read())
                continue;
            busy_.write(true);
            std::array<unsigned char, 4> data{}, enables{};
            const auto word = wdata.read().to_uint();
            const auto lanes = be.read().to_uint();
            for (unsigned i = 0; i < data.size(); ++i)
            {
                data[i] = (word >> (8 * i)) & 0xff;
                enables[i] = (lanes & (1U << i)) ? TLM_BYTE_ENABLED : TLM_BYTE_DISABLED;
            }
            tlm::tlm_generic_payload gp;
            gp.set_command(we.read() ? tlm::TLM_WRITE_COMMAND : tlm::TLM_READ_COMMAND);
            gp.set_address(addr.read().to_uint());
            gp.set_data_ptr(data.data());
            gp.set_data_length(data.size());
            gp.set_streaming_width(data.size());
            gp.set_byte_enable_ptr(lanes == 15 ? nullptr : enables.data());
            gp.set_byte_enable_length(lanes == 15 ? 0 : enables.size());
            gp.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
            sc_core::sc_time delay = sc_core::SC_ZERO_TIME;
            socket_->b_transport(gp, delay);
            if (delay != sc_core::SC_ZERO_TIME)
                wait(delay, resetn.negedge_event());
            if (resetn.read())
            {
                uint32_t result = 0;
                if (gp.is_response_ok())
                    for (unsigned i = 0; i < data.size(); ++i)
                        result |= uint32_t(data[i]) << (8 * i);
                rdata.write(result);
                err.write(!gp.is_response_ok());
                rvalid.write(true);
                wait(clk.posedge_event() | resetn.negedge_event());
            }
            rvalid.write(false);
            err.write(false);
            busy_.write(false);
        }
    }
};

struct UquintusMemorySignals
{
    sc_core::sc_signal<bool> req, we, gnt, rvalid, err;
    sc_core::sc_signal<sc_dt::sc_bv<32>> addr, wdata, rdata;
    sc_core::sc_signal<sc_dt::sc_bv<4>> be;
    void connect(UquintusMemoryBridge &bridge)
    {
        bridge.req(req);
        bridge.we(we);
        bridge.addr(addr);
        bridge.wdata(wdata);
        bridge.be(be);
        bridge.gnt(gnt);
        bridge.rvalid(rvalid);
        bridge.err(err);
        bridge.rdata(rdata);
    }
};

#endif
