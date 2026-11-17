// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#ifndef FIVP_UQUINTUS_MIF2TLM_BRIDGE_H
#define FIVP_UQUINTUS_MIF2TLM_BRIDGE_H

#include <systemc>
#include <array>
#include <cstdint>
#include <stdexcept>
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

    // The target has already committed the access before Delay/Response. Restoring
    // those states must replay the captured response, never repeat b_transport.
    using State = std::array<uint64_t, 4>;
    State snapshot() const
    {
        if (in_transport_)
            throw std::runtime_error("Cannot checkpoint an unfinished blocking transport");
        if (phase_ == Phase::Idle)
            return {};
        return { static_cast<uint64_t>(phase_), result_, error_,
                 phase_ == Phase::Delay && ready_ > sc_core::sc_time_stamp()
                     ? (ready_ - sc_core::sc_time_stamp()).value()
                     : 0 };
    }
    void restore(const State &state)
    {
        if (in_transport_ || state[0] > static_cast<uint64_t>(Phase::Response) || state[1] > UINT32_MAX ||
            state[2] > 1 || (state[0] != 1 && state[3]) || (state[0] == 0 && (state[1] || state[2])) ||
            (state[0] == 1 && state[3] == 0) || state[3] > UINT64_MAX - sc_core::sc_time_stamp().value())
            throw std::runtime_error("Invalid Uquintus memory bridge checkpoint");
        restored_ = state;
        restore_pending_ = true;
        restore_event_.notify(sc_core::SC_ZERO_TIME);
    }

  private:
    enum class Phase : uint64_t
    {
        Idle,
        Delay,
        Response
    };
    Phase phase_ = Phase::Idle;
    uint32_t result_ = 0;
    bool error_ = false, in_transport_ = false, restore_pending_ = false;
    sc_core::sc_time ready_;
    State restored_{};
    sc_core::sc_event restore_event_;
    sc_core::sc_signal<bool> busy_{ "busy" };
    void grant() { gnt.write(resetn.read() && req.read() && !busy_.read()); }
    void publish()
    {
        busy_.write(phase_ != Phase::Idle);
        rvalid.write(phase_ == Phase::Response);
        err.write(phase_ == Phase::Response && error_);
        rdata.write(phase_ == Phase::Idle ? 0 : result_);
    }
    void accept()
    {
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
        busy_.write(true);
        in_transport_ = true;
        socket_->b_transport(gp, delay);
        in_transport_ = false;
        if (!resetn.read())
        {
            phase_ = Phase::Idle;
            result_ = 0;
            error_ = false;
            return;
        }
        result_ = 0;
        error_ = !gp.is_response_ok();
        if (!error_)
            for (unsigned i = 0; i < data.size(); ++i)
                result_ |= uint32_t(data[i]) << (8 * i);
        ready_ = sc_core::sc_time_stamp() + delay;
        phase_ = delay == sc_core::SC_ZERO_TIME ? Phase::Response : Phase::Delay;
    }
    void transport()
    {
        publish();
        while (true)
        {
            const auto wake = clk.posedge_event() | resetn.negedge_event() | restore_event_;
            if (phase_ == Phase::Delay && ready_ > sc_core::sc_time_stamp())
                wait(ready_ - sc_core::sc_time_stamp(), wake);
            else
                wait(wake);
            if (restore_pending_)
            {
                phase_ = static_cast<Phase>(restored_[0]);
                result_ = static_cast<uint32_t>(restored_[1]);
                error_ = restored_[2];
                ready_ = sc_core::sc_time_stamp() + sc_core::sc_time::from_value(restored_[3]);
                restore_pending_ = false;
            }
            else if (!resetn.read())
            {
                phase_ = Phase::Idle;
                result_ = 0;
                error_ = false;
            }
            else if (phase_ == Phase::Delay && ready_ <= sc_core::sc_time_stamp())
                phase_ = Phase::Response;
            else if (clk.posedge_event().triggered())
            {
                if (phase_ == Phase::Response)
                    phase_ = Phase::Idle;
                else if (phase_ == Phase::Idle && req.read() && gnt.read())
                    accept();
            }
            publish();
        }
    }
};

struct UquintusMemorySignals
{
    sc_core::sc_signal<bool, sc_core::SC_MANY_WRITERS> req, we;
    sc_core::sc_signal<bool> gnt, rvalid, err;
    sc_core::sc_signal<sc_dt::sc_bv<32>, sc_core::SC_MANY_WRITERS> addr, wdata;
    sc_core::sc_signal<sc_dt::sc_bv<32>> rdata;
    sc_core::sc_signal<sc_dt::sc_bv<4>, sc_core::SC_MANY_WRITERS> be;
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
