// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#ifndef FIVP_MULTILEVEL_CV32_CHECKPOINT_HPP
#define FIVP_MULTILEVEL_CV32_CHECKPOINT_HPP

#include <systemc>
#include <array>
#include <cstdint>
#include <cstring>
#if defined(DEBUG)
#include "util/logging.hpp"
#endif

namespace fivp
{

// Keep the existing host-endian, unpadded referenceRTL_if.bin format. The
// scheduler decides when to capture and whether either core needs restoration.
struct CV32CheckpointInterface
{
    std::array<uint8_t, 31> bytes{};

    template <typename Core>
    static CV32CheckpointInterface capture(Core &core, uint64_t cycle)
    {
        Values values;
        values.instr_rdata = core.instr_bridge_signals_.rdata.read().to_uint();
        values.instr_gnt = static_cast<uint8_t>(core.instr_bridge_signals_.gnt.read());
        values.instr_rvalid = static_cast<uint8_t>(core.instr_bridge_signals_.rvalid.read());
        values.instr_addr = core.instr_bridge_signals_.addr.read().to_uint();
        values.data_rdata = core.data_bridge_signals_.rdata.read().to_uint();
        values.data_gnt = static_cast<uint8_t>(core.data_bridge_signals_.gnt.read());
        values.data_rvalid = static_cast<uint8_t>(core.data_bridge_signals_.rvalid.read());
        values.data_addr = core.data_bridge_signals_.addr.read().to_uint();
        values.data_we = static_cast<uint8_t>(core.data_bridge_signals_.we.read());
        values.data_be = core.data_bridge_signals_.be.read().to_uint();
        values.data_wdata = core.data_bridge_signals_.wdata.read().to_uint();
        values.instr_req = static_cast<uint8_t>(core.instr_bridge_signals_.req.read());
        values.data_req = static_cast<uint8_t>(core.data_bridge_signals_.req.read());

        CV32CheckpointInterface result;
        auto *position = result.bytes.data();
        values.each(
            [&](const auto &value)
            {
                std::memcpy(position, &value, sizeof(value));
                position += sizeof(value);
            });
        values.log(cycle);
        return result;
    }

    template <typename Core>
    void restore(Core &core, uint64_t cycle) const
    {
        Values values;
        const auto *position = bytes.data();
        values.each(
            [&](auto &value)
            {
                std::memcpy(&value, position, sizeof(value));
                position += sizeof(value);
            });

        core.instr_bridge_signals_.rdata.write(values.instr_rdata);
        core.instr_bridge_signals_.rvalid.write(values.instr_rvalid);
        core.instr_bridge_signals_.req.write(values.instr_req);
        core.instr_bridge_signals_.addr.write(values.instr_addr);
        core.data_bridge_signals_.rdata.write(values.data_rdata);
        core.data_bridge_signals_.rvalid.write(values.data_rvalid);
        core.data_bridge_signals_.addr.write(values.data_addr);
        core.data_bridge_signals_.we.write(values.data_we);
        core.data_bridge_signals_.be.write(values.data_be);
        core.data_bridge_signals_.wdata.write(values.data_wdata);
        core.data_bridge_signals_.req.write(values.data_req);

        // Let request-to-grant feedback settle before overwriting grants with
        // their checkpointed state. Callers rely on there being no final wait.
        sc_core::wait(sc_core::SC_ZERO_TIME);
        sc_core::wait(sc_core::SC_ZERO_TIME);
        core.instr_bridge_signals_.gnt.write(values.instr_gnt);
        core.data_bridge_signals_.gnt.write(values.data_gnt);
        values.log(cycle);
    }

  private:
    struct Values
    {
        uint32_t instr_rdata, instr_addr, data_rdata, data_addr, data_be, data_wdata;
        uint8_t instr_gnt, instr_rvalid, data_gnt, data_rvalid, data_we, instr_req, data_req;

        template <typename Operation>
        void each(Operation operation)
        {
            operation(instr_rdata);
            operation(instr_gnt);
            operation(instr_rvalid);
            operation(instr_addr);
            operation(data_rdata);
            operation(data_gnt);
            operation(data_rvalid);
            operation(data_addr);
            operation(data_we);
            operation(data_be);
            operation(data_wdata);
            operation(instr_req);
            operation(data_req);
        }

        void log(uint64_t cycle) const
        {
#if defined(DEBUG)
            std::stringstream ss;
            ss << cycle << "\n instr_rdata_i[0x" << std::hex << static_cast<int>(instr_rdata) << "]\n"
               << " instr_rvalid_i[0x" << std::hex << static_cast<int>(instr_rvalid) << "]\n"
               << " instr_addr_o[0x" << std::hex << static_cast<int>(instr_addr) << "]\n"
               << " instr_req_o[0x" << std::hex << static_cast<int>(instr_req) << "]\n"
               << " data_rdata_i[0x" << std::hex << static_cast<int>(data_rdata) << "]\n"
               << " data_gnt_i[0x" << std::hex << static_cast<int>(data_gnt) << "]\n"
               << " data_rvalid_i[0x" << std::hex << static_cast<int>(data_rvalid) << "]\n"
               << " data_addr_o[0x" << std::hex << static_cast<int>(data_addr) << "]\n"
               << " data_we_o[0x" << std::hex << static_cast<int>(data_we) << "]\n"
               << " data_be_o[0x" << std::hex << static_cast<int>(data_be) << "]\n"
               << " data_wdata_o[0x" << std::hex << static_cast<int>(data_wdata) << "]\n"
               << " data_req_o[0x" << std::hex << static_cast<int>(data_req) << "]\n"
               << std::dec << std::endl;
            util::logging::LOG_DEBUG(ss.str());
#else
            (void)cycle;
#endif
        }
    };
};

} // namespace fivp

#endif
