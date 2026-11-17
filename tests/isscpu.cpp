// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "vp/isscpu.hpp"
#include <tlm_utils/simple_target_socket.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <iostream>
#include <string>
#include <vector>

namespace
{
using Status = etiss_sc::CPU::CPUStatus;

// Only expose observations; all execution, callbacks and transactions are real.
struct ProbeCPU final : fivp::ISSCPU
{
    using ISSCPU::ISSCPU;
    Status status() const { return status_; }
    tlm::tlm_response_status response() const { return payload_.get_response_status(); }
};

struct Memory final : sc_core::sc_module
{
    static constexpr uint64_t base = 0x100000000ULL;
    tlm_utils::simple_target_socket<Memory> socket{ "socket" };
    std::array<uint8_t, 512> bytes{};
    tlm::tlm_response_status response{ tlm::TLM_OK_RESPONSE };
    int debug_length{ -1 };
    unsigned transactions{ 0 }, debug_calls{ 0 }, dmi_calls{ 0 };

    Memory(sc_core::sc_module_name name, uint8_t seed)
        : sc_module(name)
    {
        for (unsigned i = 0; i < bytes.size(); ++i)
            bytes[i] = seed + (i & 0xf);
        socket.register_b_transport(this, &Memory::transport);
        socket.register_transport_dbg(this, &Memory::debug);
        socket.register_get_direct_mem_ptr(this, &Memory::dmi);
    }
    void transfer(tlm::tlm_generic_payload &gp)
    {
        assert(gp.get_address() >= base && gp.get_address() + gp.get_data_length() <= base + bytes.size());
        assert(gp.get_data_length() == 4 && gp.get_streaming_width() == 4);
        assert(gp.get_byte_enable_ptr() == nullptr && !gp.is_dmi_allowed());
        assert(gp.get_response_status() == tlm::TLM_INCOMPLETE_RESPONSE);
        if (response == tlm::TLM_OK_RESPONSE)
        {
            auto *memory = bytes.data() + gp.get_address() - base;
            if (gp.is_read())
                std::copy_n(memory, 4, gp.get_data_ptr());
            else
            {
                assert(gp.is_write());
                std::copy_n(gp.get_data_ptr(), 4, memory);
            }
        }
        gp.set_response_status(response);
    }
    void transport(tlm::tlm_generic_payload &gp, sc_core::sc_time &)
    {
        ++transactions;
        transfer(gp);
    }
    unsigned debug(tlm::tlm_generic_payload &gp)
    {
        ++debug_calls;
        transfer(gp);
        return debug_length < 0 ? gp.get_data_length() : static_cast<unsigned>(debug_length);
    }
    bool dmi(tlm::tlm_generic_payload &gp, tlm::tlm_dmi &result)
    {
        ++dmi_calls;
        const bool restricted = gp.get_address() >= base + 256;
        const auto offset = restricted ? 256 : 0;
        result.set_start_address(base + offset);
        result.set_end_address(base + offset + 255);
        result.set_dmi_ptr(bytes.data() + offset);
        if (restricted)
            result.allow_write();
        else
            result.allow_read_write();
        return true;
    }
};
} // namespace

int sc_main(int argc, char **argv)
{
    assert(argc == 2);
    const bool is_s = std::string(argv[1]) == "cv32e40s";
    assert(is_s || std::string(argv[1]) == "cv32e40p");
    etiss::Initializer initializer(1, argv);
    etiss::cfg().set<std::string>("arch.cpu", "RV32IMACFD");
    etiss::cfg().set<uint64_t>("arch.cpu_cycle_time_ps", 1000);
    etiss_sc::CPUParams params;
    params.etiss_init_ = &initializer;
    Boot_type boot = Boot_type::FAST_FORWARD_ISS;
    ProbeCPU cpu("cpu", std::move(params), boot, { is_s, !is_s });
    Memory instruction("instruction", 0x10), data("data", 0xd0);
    sc_core::sc_signal<bool> reset("reset"), clock("clock");
    cpu.rst_i_(reset);
    cpu.clk_i_(clock);
    cpu.instr_sock_i_->bind(instruction.socket);
    cpu.data_sock_i_->bind(data.socket);
    cpu.setup();
    etiss::uint64 entry = 0x12345678;
    cpu.get_core()->reset(&entry);
    auto *state = cpu.get_etiss_cpu_struct();
    const auto initial_time = state->cpuTime_ps;
    std::vector<Status> notifications;
    cpu.set_terminate_callback([&](Status status) { notifications.push_back(status); });

    // Read the referenced boot mode when the real SystemC thread starts.
    // No JIT execution, bus access, callback or architectural advance is allowed.
    boot = Boot_type::NONE;
    sc_core::sc_start(1, sc_core::SC_NS);
    assert(cpu.status() == Status::FINISHED);
    assert(state->instructionPointer == entry && state->cpuTime_ps == initial_time);
    assert(instruction.transactions == 0 && instruction.debug_calls == 0 && data.transactions == 0);
    assert(notifications.empty());

    std::array<uint8_t, 4> buffer{};
    auto read = [&](uint64_t address = Memory::base + 4)
    { return cpu.dread(cpu.handle, state, address, buffer.data(), buffer.size()); };
    auto write = [&] { return cpu.dwrite(cpu.handle, state, Memory::base + 4, buffer.data(), buffer.size()); };
    auto debug_read = [&](uint64_t address = Memory::base + 4)
    { return cpu.dbg_read(cpu.handle, address, buffer.data(), buffer.size()); };
    auto debug_write = [&] { return cpu.dbg_write(cpu.handle, Memory::base + 4, buffer.data(), buffer.size()); };

    // Reset is checked before transport, including the synthetic startup reset.
    assert(read() == etiss::RETURNCODE::RESET && data.transactions == 0);
    assert(write() == etiss::RETURNCODE::RESET && data.transactions == 0);
    reset.write(true);
    sc_core::sc_start(1, sc_core::SC_NS);
    reset.write(false);
    sc_core::sc_start(1, sc_core::SC_NS);
    assert(read() == etiss::RETURNCODE::NOERROR);
    assert((buffer == std::array<uint8_t, 4>{ 0xd4, 0xd5, 0xd6, 0xd7 }));
    buffer = { 1, 2, 3, 4 };
    assert(write() == etiss::RETURNCODE::NOERROR);
    buffer.fill(0);
    assert(read() == etiss::RETURNCODE::NOERROR);
    assert((buffer == std::array<uint8_t, 4>{ 1, 2, 3, 4 }));
    assert(instruction.transactions == 0 && instruction.debug_calls == 0);

    for (auto error :
         { tlm::TLM_ADDRESS_ERROR_RESPONSE, tlm::TLM_GENERIC_ERROR_RESPONSE, tlm::TLM_INCOMPLETE_RESPONSE })
    {
        data.response = error;
        const auto previous = notifications.size();
        assert(write() == etiss::RETURNCODE::NOERROR && notifications.size() == previous);
        assert(read() == etiss::RETURNCODE::CPUFINISHED);
        assert(notifications.size() == previous + 1 && notifications.back() == Status::STUCK);
        data.response = tlm::TLM_OK_RESPONSE;
        assert(read() == etiss::RETURNCODE::NOERROR);
    }

    const auto previous = notifications.size();
    assert(debug_read() == etiss::RETURNCODE::NOERROR);
    assert((buffer == std::array<uint8_t, 4>{ 0x14, 0x15, 0x16, 0x17 }));
    instruction.debug_length = 2;
    assert(debug_read() == etiss::RETURNCODE::IBUS_READ_ERROR);
    assert(debug_write() == etiss::RETURNCODE::IBUS_WRITE_ERROR);
    assert(notifications.size() == previous);
    instruction.response = tlm::TLM_ADDRESS_ERROR_RESPONSE;
    assert(debug_write() == etiss::RETURNCODE::NOERROR);
    assert(cpu.response() == tlm::TLM_OK_RESPONSE && notifications.size() == previous);
    assert(debug_read() == etiss::RETURNCODE::CPUFINISHED);
    assert(cpu.response() == tlm::TLM_OK_RESPONSE);
    assert(notifications.size() == previous + 1 && notifications.back() == Status::STUCK);
    const auto reads_before = data.transactions;
    assert(read() == (is_s ? etiss::RETURNCODE::NOERROR : etiss::RETURNCODE::CPUFINISHED));
    assert(data.transactions == reads_before + (is_s ? 1U : 0U));
    assert(read() == etiss::RETURNCODE::NOERROR);

    // setupDMI populates the real ETISS-SC cache through the data socket. S uses
    // it for debug access; P still sends every debug access to the instruction bus.
    instruction.response = tlm::TLM_OK_RESPONSE;
    instruction.debug_length = -1;
    cpu.setupDMI(Memory::base);
    const auto debug_before = instruction.debug_calls;
    assert(debug_read() == etiss::RETURNCODE::NOERROR);
    const std::array<uint8_t, 4> expected =
        is_s ? std::array<uint8_t, 4>{ 1, 2, 3, 4 } : std::array<uint8_t, 4>{ 0x14, 0x15, 0x16, 0x17 };
    assert(buffer == expected);
    buffer = { 0xa1, 0xb2, 0xc3, 0xd4 };
    assert(debug_write() == etiss::RETURNCODE::NOERROR);
    const auto &written = is_s ? data.bytes : instruction.bytes;
    assert(std::equal(buffer.begin(), buffer.end(), written.begin() + 4));
    assert(instruction.debug_calls == debug_before + (is_s ? 0U : 2U));
    assert(data.dmi_calls == 1 && data.debug_calls == 0);

    // A matching but read-denied S DMI range takes the legacy direct fallback:
    // the short/error reply remains IBUS_READ_ERROR, without STUCK or normalization.
    cpu.setupDMI(Memory::base + 256);
    instruction.response = tlm::TLM_GENERIC_ERROR_RESPONSE;
    instruction.debug_length = 0;
    const auto errors_before = notifications.size();
    assert(debug_read(Memory::base + 260) ==
           (is_s ? etiss::RETURNCODE::IBUS_READ_ERROR : etiss::RETURNCODE::CPUFINISHED));
    assert(cpu.response() == (is_s ? tlm::TLM_GENERIC_ERROR_RESPONSE : tlm::TLM_OK_RESPONSE));
    assert(notifications.size() == errors_before + (is_s ? 0U : 1U));
    assert(cpu.status() == Status::FINISHED && state->instructionPointer == entry);
    std::cout << "PASS ISS callbacks: reset, memory errors, STUCK, debug DMI and dormant direct RTL\n";
    return 0;
}
