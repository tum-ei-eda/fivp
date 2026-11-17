// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cv32e40s/vp/rmap.h
/// @date 2023-11-20
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __CV32E40S_VP_RMAP_H__
#define __CV32E40S_VP_RMAP_H__

#include "multilevel/cv32_refinementmap.hpp"

class RMap : public fivp::CV32RefinementMap
{
  public:
    static RegisterMap<uint32_t, CSR> create_CSR_map(const std::string &module)
    {
        return create_register_map<uint32_t, CSR>(module, {
                                                              { 0x300, "CSR768", "csr.mstatus" },
                                                              { 0x301, "CSR769", "X0" },
                                                              { 0x304, "CSR772", "csr.mie" },
                                                              { 0x305, "CSR773", "csr.mtvec" },
                                                              { 0x340, "CSR832", "csr.mscratch" },
                                                              { 0x341, "CSR833", "csr.mepc" },
                                                              { 0x342, "CSR834", "csr.mcause" },
                                                              { 0x343, "CSR835", "X0" },
                                                              { 0x344, "CSR836", "csr.mip" },
                                                          });
    }
};

using VRTLCoreStruct = fivp::CV32CoreStruct;

#endif /* __CV32E40S_VP_RMAP_H__ */
