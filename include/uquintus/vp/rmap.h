// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#ifndef FIVP_UQUINTUS_RMAP_H
#define FIVP_UQUINTUS_RMAP_H

#include "multilevel/refinementmap.hpp"

struct RMap : fivp::RefinementMap
{
    template <RegType Kind>
    using Register = MapRegister<uint32_t, Kind>;
    static auto gprs(const std::string &module) { return create_numbered_map<uint32_t, GPR>(module, "X"); }
    static auto privilege(const std::string &module)
    {
        return create_register_map<uint32_t, PRIV>(module, { { 0, "PRIV", "priv_lvl" } });
    }
    static auto csrs(const std::string &module)
    {
        // Every value is read from the RTL CSR implementation through DPI.
        // RV32 counters expose low/high halves and their user-visible aliases.
        return create_register_map<uint32_t, CSR>(
            module, {
                        { 0x300, "CSR768", "csr.mstatus" },    { 0x301, "CSR769", "csr.misa" },
                        { 0x304, "CSR772", "csr.mie" },        { 0x305, "CSR773", "csr.mtvec" },
                        { 0x306, "CSR774", "csr.mcounteren" }, { 0x320, "CSR800", "csr.mcountinhibit" },
                        { 0x340, "CSR832", "csr.mscratch" },   { 0x341, "CSR833", "csr.mepc" },
                        { 0x342, "CSR834", "csr.mcause" },     { 0x343, "CSR835", "csr.mtval" },
                        { 0x344, "CSR836", "csr.mip" },        { 0xb00, "CSR2816", "csr.mcycle" },
                        { 0xb80, "CSR2944", "csr.mcycleh" },   { 0xb02, "CSR2818", "csr.minstret" },
                        { 0xb82, "CSR2946", "csr.minstreth" }, { 0xc00, "CSR3072", "csr.cycle" },
                        { 0xc80, "CSR3200", "csr.cycleh" },    { 0xc02, "CSR3074", "csr.instret" },
                        { 0xc82, "CSR3202", "csr.instreth" },  { 0xf14, "CSR3860", "csr.mhartid" },
                    });
    }
};

struct VRTLCoreStruct : fivp::CPUStruct<uint32_t>
{
    explicit VRTLCoreStruct(const std::string &module)
        : fivp::CPUStruct<uint32_t>(
              RMap::Register<fivp::RefinementMap::IP>(0, "instructionPointer", module, "resume.pc"), RMap::gprs(module),
              RMap::csrs(module), {}, RMap::privilege(module))
    {
    }
};

#endif
