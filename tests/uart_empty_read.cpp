// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich
#include <tlm_utils/simple_initiator_socket.h>
#include "uart.h"
#include <cassert>
#include <deque>

struct Test : sc_core::sc_module
{
    vpvper::pulpino::UART<Test> uart{ "uart", { 0, 0x1000, 1, 8 }, this };
    tlm_utils::simple_initiator_socket<Test, 0> bus{ "bus" };
    tlm_utils::simple_initiator_socket<Test> notify{ "notify" };
    tlm_utils::simple_target_socket<Test> terminal{ "terminal" };
    sc_core::sc_signal<bool> reset{ "reset" }, irq{ "irq" };
    std::deque<unsigned char> input;
    unsigned reads = 0, writes = 0;
    unsigned char transmitted = 0;
    bool complete = false;
    SC_HAS_PROCESS(Test);
    explicit Test(sc_core::sc_module_name name)
        : sc_module(name)
    {
        bus.bind(*uart.sock_t_.get());
        notify.bind(*uart.sock_t_ext_);
        uart.sock_i_->bind(terminal);
        uart.rst_in_(reset);
        uart.bindIRQ(0, &irq);
        terminal.register_b_transport(this, &Test::backend);
        SC_THREAD(run);
    }
    void available(bool ready)
    {
        unsigned char value = ready;
        tlm::tlm_generic_payload gp;
        gp.set_data_ptr(&value);
        gp.set_data_length(1);
        sc_core::sc_time delay = sc_core::SC_ZERO_TIME;
        notify->b_transport(gp, delay);
        assert(gp.is_response_ok());
    }
    void backend(tlm::tlm_generic_payload &gp, sc_core::sc_time &)
    {
        if (gp.is_read())
        {
            ++reads;
            if (input.empty())
            {
                gp.set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
                return;
            }
            *gp.get_data_ptr() = input.front();
            input.pop_front();
            available(!input.empty());
        }
        else
        {
            ++writes;
            transmitted = *gp.get_data_ptr();
        }
        gp.set_response_status(tlm::TLM_OK_RESPONSE);
    }
    uint32_t access(uint64_t address, bool write = false, uint32_t value = 0)
    {
        unsigned char data[4] = { static_cast<unsigned char>(value), 0, 0, 0 };
        tlm::tlm_generic_payload gp;
        gp.set_command(write ? tlm::TLM_WRITE_COMMAND : tlm::TLM_READ_COMMAND);
        gp.set_address(address);
        gp.set_data_ptr(data);
        gp.set_data_length(4);
        gp.set_streaming_width(4);
        sc_core::sc_time delay = sc_core::SC_ZERO_TIME;
        bus->b_transport(gp, delay);
        assert(gp.is_response_ok());
        return uint32_t(data[0]) | uint32_t(data[1]) << 8 | uint32_t(data[2]) << 16 | uint32_t(data[3]) << 24;
    }
    void run()
    {
        wait(sc_core::SC_ZERO_TIME);
        assert((access(0x14) & 1) == 0);
        assert(access(0) == 0 && access(0) == 0 && reads == 0);
        input = { 0x41, 0x42 };
        available(true);
        assert(access(0x14) & 1);
        assert(access(0) == 0x41 && reads == 1);
        assert(access(0x14) & 1);
        assert(access(0) == 0x42 && reads == 2);
        assert((access(0x14) & 1) == 0);
        // Same 32-bit bus read as instruction fetch; no new host receive.
        assert(access(0) == 0x42 && access(0) == 0x42 && reads == 2);
        access(0, true, 0x55);
        assert(writes == 1 && transmitted == 0x55);
        assert(access(0) == 0x42 && reads == 2);
        access(0x0c, true, 0x80);
        access(0, true, 0x77);
        assert(access(0) == 0x77 && reads == 2 && writes == 1);
        access(0x0c, true, 0);
        assert(access(0) == 0x42);
        complete = true;
        sc_core::sc_stop();
    }
};
int sc_main(int, char **)
{
    Test test{ "test" };
    sc_core::sc_start();
    assert(test.complete);
    return 0;
}
