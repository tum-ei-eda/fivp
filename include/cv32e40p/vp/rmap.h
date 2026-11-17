// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cv32e40p/vp/rmap.h
/// @date 2022-07-30
/// @author Lasse Urban (lasse.urban@tum.de)
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __CV32E40P_VP_RMAP_H__
#define __CV32E40P_VP_RMAP_H__

#include "multilevel/cv32_refinementmap.hpp"

#include "util/riscv_encoding.hpp"

// SystemVerilog pipeline control is specific to the P switching path.
extern "C"
{
    extern void sv_set_id_invalid();
    extern void sv_set_ex_invalid();
}

class RMap : public fivp::CV32RefinementMap
{
  public:
    static RegisterMap<uint32_t, CSR> create_CSR_map(const std::string &module)
    {
        return create_register_map<uint32_t, CSR>(
            module, {
                        { CSR_MSTATUS, "CSR768", "csr.mstatus" },
                        { CSR_MISA, "CSR769", "X0" },
                        { CSR_MEDELEG, "CSR770", "X0" },
                        { CSR_MIDELEG, "CSR770", "X0" }, // Preserve the legacy ISS name and capture fallback.
                        { CSR_MIE, "CSR772", "csr.mie" },
                        { CSR_MTVEC, "CSR773", "csr.mtvec" },
                        { CSR_MSCRATCH, "CSR832", "csr.mscratch" },
                        { CSR_MEPC, "CSR833", "csr.mepc" },
                        { CSR_MCAUSE, "CSR834", "csr.mcause" },
                        { CSR_MTVAL, "CSR835", "X0" },
                        { CSR_MIP, "CSR836", "csr.mip" },
                    });
    }
};

using VRTLCoreStruct = fivp::CV32CoreStruct;

static void flush_vrtl_pipeline_manually(
    sc_core::sc_in<bool> &clk_i, fivp::RefinementMap::MapRegister<uint32_t, fivp::RefinementMap::CSR> *mepc_reg,
    fivp::RefinementMap::MapRegister<uint32_t, fivp::RefinementMap::CSR> *ref_core_mepc_reg, etiss_sc::CPU *iss_cpu,
    bool &iss_cpu_paused_flag)
{
    std::string vrtl_core_name = mepc_reg->get_module_name();
    std::string vrtl_ref_core_name = ref_core_mepc_reg ? ref_core_mepc_reg->get_module_name() : "";

    for (int i = 3; i > 0; i--)
    {
        wait(clk_i.posedge_event());

        svSetScope(svGetScopeFromName(vrtl_core_name.c_str()));
        sv_set_id_invalid();
        sv_set_ex_invalid();

        if (ref_core_mepc_reg)
        {
            svSetScope(svGetScopeFromName(vrtl_ref_core_name.c_str()));
            sv_set_id_invalid();
            sv_set_ex_invalid();
        }
    }

    wait(clk_i.negedge_event());

    uint32_t iss_pc = iss_cpu->get_core_struct()->findName("instructionPointer")->read();
    mepc_reg->write(iss_pc);
    if (ref_core_mepc_reg)
        ref_core_mepc_reg->write(iss_pc);

    iss_cpu->wake_up_cpu();
    iss_cpu_paused_flag = false;

    wait(clk_i.posedge_event());

    svSetScope(svGetScopeFromName(vrtl_core_name.c_str()));
    sv_set_ex_invalid();

    if (ref_core_mepc_reg)
    {
        svSetScope(svGetScopeFromName(vrtl_ref_core_name.c_str()));
        sv_set_ex_invalid();
    }
}

#endif /* __CV32E40P_VP_RMAP_H__ */
