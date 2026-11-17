// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#ifndef FIVP_MULTILEVEL_CV32E40S_CHECKPOINT_HPP
#define FIVP_MULTILEVEL_CV32E40S_CHECKPOINT_HPP

#include "multilevel/cv32_checkpoint.hpp"
#include <algorithm>
#include <istream>

namespace fivp
{

// S has protected OBI interfaces. Restoring payloads without their parity,
// checksum and protection signals can manufacture an alert on the next edge.
// Use an explicit S format marker: old P-style 31-byte S snapshots are incomplete.
// Fields retain the existing host-endian serialization. The P codec and its
// existing on-disk representation remain unchanged.
struct CV32E40SCheckpointInterface
{
    static constexpr std::array<uint8_t, 4> magic{ 'S', 'O', 'B', '1' };
    std::array<uint8_t, 55> bytes{};

    bool valid() const { return std::equal(magic.begin(), magic.end(), bytes.begin()); }

    bool read(std::istream &stream)
    {
        stream.read(reinterpret_cast<char *>(bytes.data()), bytes.size());
        return stream.gcount() == bytes.size() && stream.peek() == std::istream::traits_type::eof() && valid();
    }

    template <typename Core>
    static CV32E40SCheckpointInterface capture(Core &core, uint64_t cycle)
    {
        CV32E40SCheckpointInterface result;
        std::copy(magic.begin(), magic.end(), result.bytes.begin());
        const auto payload = CV32CheckpointInterface::capture(core, cycle);
        std::copy(payload.bytes.begin(), payload.bytes.end(), result.bytes.begin() + magic.size());
        auto *position = result.bytes.data() + magic.size() + payload.bytes.size();
        auto capture_bus = [&](auto &bus)
        {
            auto append = [&](auto value)
            {
                std::memcpy(position, &value, sizeof(value));
                position += sizeof(value);
            };
            append(static_cast<uint8_t>(bus.reqpar.read()));
            append(static_cast<uint8_t>(bus.gntpar.read()));
            append(static_cast<uint8_t>(bus.rvalidpar.read()));
            append(static_cast<uint16_t>(bus.achk.read().to_uint()));
            append(static_cast<uint8_t>(bus.memtype.read().to_uint()));
            append(static_cast<uint8_t>(bus.prot.read().to_uint()));
            append(static_cast<uint8_t>(bus.dbg.read()));
            append(static_cast<uint8_t>(bus.err.read()));
            append(static_cast<uint8_t>(bus.rchk.read().to_uint()));
        };
        capture_bus(core.instr_bridge_signals_);
        capture_bus(core.data_bridge_signals_);
        return result;
    }

    template <typename Core>
    bool restore(Core &core, uint64_t cycle) const
    {
        if (!valid())
            return false;
        CV32CheckpointInterface payload;
        std::copy_n(bytes.begin() + magic.size(), payload.bytes.size(), payload.bytes.begin());
        const auto *position = bytes.data() + magic.size() + payload.bytes.size();
        auto restore_bus = [&](auto &bus)
        {
            auto take8 = [&]() { return *position++; };
            bus.reqpar.write(take8());
            const auto gntpar = take8();
            bus.rvalidpar.write(take8());
            uint16_t achk;
            std::memcpy(&achk, position, sizeof(achk));
            position += sizeof(achk);
            bus.achk.write(achk);
            bus.memtype.write(take8());
            bus.prot.write(take8());
            bus.dbg.write(take8());
            bus.err.write(take8());
            bus.rchk.write(take8());
            return gntpar;
        };
        const auto instr_gntpar = restore_bus(core.instr_bridge_signals_);
        const auto data_gntpar = restore_bus(core.data_bridge_signals_);
        payload.restore(core, cycle);
        // Request feedback drives both grant and its parity. Restore both after
        // the same settling deltas, preserving the caller's no-final-wait rule.
        core.instr_bridge_signals_.gntpar.write(instr_gntpar);
        core.data_bridge_signals_.gntpar.write(data_gntpar);
        return true;
    }
};

} // namespace fivp

#endif
