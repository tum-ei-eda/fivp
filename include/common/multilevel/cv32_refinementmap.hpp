// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

#ifndef FIVP_MULTILEVEL_CV32_REFINEMENTMAP_HPP
#define FIVP_MULTILEVEL_CV32_REFINEMENTMAP_HPP

#include "multilevel/refinementmap.hpp"

namespace fivp
{

class CV32RefinementMap : public RefinementMap
{
  public:
    static auto create_GPR_map(const std::string &module) { return create_numbered_map<uint32_t, GPR>(module, "X"); }

    static MapRegister<uint32_t, IP> create_IP_map(const std::string &module)
    {
        return MapRegister<uint32_t, IP>(0, "instructionPointer", module, "id.pc");
    }

    static SampleRegister<uint32_t> create_register(const std::string &module, const std::string &name)
    {
        return SampleRegister<uint32_t>(0, name, module, name);
    }
};

// Shared CV32 pipeline observations; backend capture/DPI selection stays in MapRegister.

struct CV32CoreStruct : virtual fivp::CPUStruct<uint32_t>
{
    fivp::RefinementMap::CtrlSignal id_valid;
    fivp::RefinementMap::CtrlSignal halt_id;
    fivp::RefinementMap::CtrlSignal is_decoding;
    fivp::RefinementMap::CtrlSignal is_illegal;
    fivp::RefinementMap::CtrlSignal ex_ready;
    fivp::RefinementMap::CtrlSignal ex_valid;
    fivp::RefinementMap::CtrlSignal lsu_busy;
    fivp::RefinementMap::CtrlSignal lsu_we_ex;
    fivp::RefinementMap::CtrlSignal wb_fw_we;
    fivp::RefinementMap::CtrlSignal wb_valid;
    fivp::RefinementMap::SampleRegister<uint32_t> wb_fw_addr_reg;
    fivp::RefinementMap::SampleRegister<uint32_t> wb_fw_data_reg;
    fivp::RefinementMap::CtrlSignal alu_fw_we;
    fivp::RefinementMap::SampleRegister<uint32_t> alu_fw_addr_reg;
    fivp::RefinementMap::SampleRegister<uint32_t> alu_fw_data_reg;
    CV32CoreStruct(fivp::RefinementMap::MapRegister<uint32_t, fivp::RefinementMap::IP> &&ip,
                   std::map<int, fivp::RefinementMap::MapRegister<uint32_t, fivp::RefinementMap::GPR>> &&gprs,
                   std::map<int, fivp::RefinementMap::MapRegister<uint32_t, fivp::RefinementMap::CSR>> &&csrs,
                   fivp::RefinementMap::CtrlSignal &&id_valid, fivp::RefinementMap::CtrlSignal &&halt_id,
                   fivp::RefinementMap::CtrlSignal &&is_decoding, fivp::RefinementMap::CtrlSignal &&is_illegal,
                   fivp::RefinementMap::CtrlSignal &&ex_ready, fivp::RefinementMap::CtrlSignal &&ex_valid,
                   fivp::RefinementMap::CtrlSignal &&lsu_busy, fivp::RefinementMap::CtrlSignal &&lsu_we_ex,
                   fivp::RefinementMap::CtrlSignal &&wb_fw_we, fivp::RefinementMap::CtrlSignal &&wb_valid,
                   fivp::RefinementMap::SampleRegister<uint32_t> &&wb_fw_addr_reg,
                   fivp::RefinementMap::SampleRegister<uint32_t> &&wb_fw_data_reg,
                   fivp::RefinementMap::CtrlSignal &&alu_fw_we,
                   fivp::RefinementMap::SampleRegister<uint32_t> &&alu_fw_addr_reg,
                   fivp::RefinementMap::SampleRegister<uint32_t> &&alu_fw_data_reg)
        : fivp::CPUStruct<uint32_t>(std::move(ip), std::move(gprs), std::move(csrs))
        , id_valid(id_valid)
        , halt_id(halt_id)
        , is_decoding(is_decoding)
        , is_illegal(is_illegal)
        , ex_ready(ex_ready)
        , ex_valid(ex_valid)
        , lsu_busy(lsu_busy)
        , lsu_we_ex(lsu_we_ex)
        , wb_fw_we(wb_fw_we)
        , wb_valid(wb_valid)
        , wb_fw_addr_reg(wb_fw_addr_reg)
        , wb_fw_data_reg(wb_fw_data_reg)
        , alu_fw_we(alu_fw_we)
        , alu_fw_addr_reg(alu_fw_addr_reg)
        , alu_fw_data_reg(alu_fw_data_reg)
    {
    }

    virtual ~CV32CoreStruct() = default;
};

} // namespace fivp

#endif
