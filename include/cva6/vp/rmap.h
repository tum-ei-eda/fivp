// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

#ifndef FIVP_CVA6_RMAP_H
#define FIVP_CVA6_RMAP_H
#include "multilevel/refinementmap.hpp"
#include <cstdint>

struct RMap : fivp::RefinementMap
{
    template <fivp::RefinementMap::RegType Kind>
    using Register = fivp::RefinementMap::MapRegister<uint64_t, Kind>;
    static auto gprs(std::string const &module) { return create_numbered_map<uint64_t, GPR>(module, "X"); }
    static auto fprs(std::string const &module) { return create_numbered_map<uint64_t, FPR>(module, "F"); }
    static auto privilege(std::string const &module)
    {
        return create_register_map<uint64_t, PRIV>(module, {
                                                               { 0, "PRIV", "priv_lvl" },
                                                           });
    }
    static auto csrs(std::string const &module)
    {
        return create_register_map<uint64_t, CSR>(
            module, {
                        { 1, "CSR1", "csr.fflags" },         { 2, "CSR2", "csr.frm" },
                        { 3, "CSR3", "csr.fcsr" },           { 256, "CSR256", "csr.sstatus" },
                        { 260, "CSR260", "csr.sie" },        { 261, "CSR261", "csr.stvec" },
                        { 262, "CSR262", "csr.scounteren" }, { 320, "CSR320", "csr.sscratch" },
                        { 321, "CSR321", "csr.sepc" },       { 322, "CSR322", "csr.scause" },
                        { 323, "CSR323", "csr.stval" },      { 324, "CSR324", "csr.sip" },
                        { 384, "CSR384", "csr.satp" },       { 768, "CSR768", "csr.mstatus" },
                        { 769, "CSR769", "csr.misa" },       { 770, "CSR770", "csr.medeleg" },
                        { 771, "CSR771", "csr.mideleg" },    { 772, "CSR772", "csr.mie" },
                        { 773, "CSR773", "csr.mtvec" },      { 774, "CSR774", "csr.mcounteren" },
                        { 832, "CSR832", "csr.mscratch" },   { 833, "CSR833", "csr.mepc" },
                        { 834, "CSR834", "csr.mcause" },     { 835, "CSR835", "csr.mtval" },
                        { 836, "CSR836", "csr.mip" },        { 928, "CSR928", "csr.pmpcfg0" },
                        { 930, "CSR930", "csr.pmpcfg2" },    { 944, "CSR944", "csr.pmpaddr0" },
                        { 945, "CSR945", "csr.pmpaddr1" },   { 946, "CSR946", "csr.pmpaddr2" },
                        { 947, "CSR947", "csr.pmpaddr3" },   { 948, "CSR948", "csr.pmpaddr4" },
                        { 949, "CSR949", "csr.pmpaddr5" },   { 950, "CSR950", "csr.pmpaddr6" },
                        { 951, "CSR951", "csr.pmpaddr7" },   { 952, "CSR952", "csr.pmpaddr8" },
                        { 953, "CSR953", "csr.pmpaddr9" },   { 954, "CSR954", "csr.pmpaddr10" },
                        { 955, "CSR955", "csr.pmpaddr11" },  { 956, "CSR956", "csr.pmpaddr12" },
                        { 957, "CSR957", "csr.pmpaddr13" },  { 958, "CSR958", "csr.pmpaddr14" },
                        { 959, "CSR959", "csr.pmpaddr15" },  { 2816, "CSR2816", "csr.mcycle" },
                        { 2818, "CSR2818", "csr.minstret" },
                    });
    }
};
struct VRTLCoreStruct : fivp::CPUStruct<uint64_t>
{
    explicit VRTLCoreStruct(std::string const &module)
        : fivp::CPUStruct<uint64_t>(
              RMap::Register<fivp::RefinementMap::IP>(0, "instructionPointer", module, "retire.pc"), RMap::gprs(module),
              RMap::csrs(module), RMap::fprs(module), RMap::privilege(module))
    {
    }
};
#endif
