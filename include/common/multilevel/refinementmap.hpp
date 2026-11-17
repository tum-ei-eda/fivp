// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file refinementmap.h
/// @date 2022-12-30
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_MULTILEVEL_REFINEMENTMAP_HPP__
#define __COMMON_MULTILEVEL_REFINEMENTMAP_HPP__

#include <string>
#include <map>
#include <initializer_list>
#include "pi/signalcapture.hpp"
#include "svdpi.h"

// SystemVerilog functions to manipulate cores
extern "C"
{
    extern unsigned long sv_read_PC(void);
    extern unsigned long sv_read_GPR(int);
    extern unsigned long sv_read_CSR(int);
    extern unsigned long sv_read_FPR(int);
    extern unsigned long sv_read_PRIV(void);

    extern void sv_write_GPR(int, unsigned long);
    extern void sv_write_CSR(int, unsigned long);
    extern void sv_write_FPR(int, unsigned long);
    extern void sv_write_PRIV(unsigned long);
    extern void sv_write_PC(unsigned long);
}

#ifndef FIVP_DPI_REGISTER_READS
#define LEGACY
#endif

namespace fivp
{

class RefinementMap
{
  public:
    enum RegType
    {
        IP,
        GPR,
        CSR,
        UNDEF,
        FPR,
        PRIV
    };
    typedef vrtlfi::pi::Signal<uint8_t> CtrlSignal;

    template <typename xlen_t>
    struct RegBase
    {
        std::string name_;
        std::string module_name_;
        std::string const &get_name() const { return name_; }
        std::string const &get_module_name() const { return module_name_; }

        RegBase(std::string pretty_name, std::string module_name)
            : name_(pretty_name)
            , module_name_(module_name)
        {
        }
        virtual xlen_t read() const = 0;
        virtual bool write(xlen_t const &data) = 0;
    };

    template <typename xlen_t, RegType type_t>
    class MapRegister : public RegBase<xlen_t>
    {
      private:
        const int id_;

        // Older RV32 wrappers expose no privilege DPI functions, even though
        // their architectural state contains an empty PRIV map. Keep those
        // virtual methods linkable and opt in only wrappers providing the API.
#ifdef FIVP_DPI_PRIVILEGE_ACCESS
        static constexpr bool dpi_privilege_access = true;
#else
        static constexpr bool dpi_privilege_access = sizeof(xlen_t) == 8;
#endif

#ifdef LEGACY
        vrtlfi::pi::Signal<xlen_t> register_;
#endif

      public:
        // pretty_name is the register name in ETISS
        // module_name is the name of the SystemVerilog module (e.g. "vrtl_core{x}.cv32e40p", where x is indexing of
        // faulty:1, reference:2) full_name is the name used in cv32e40p_top.sv
        MapRegister(int id, /*RegType reg_type,*/ std::string pretty_name, std::string module_name,
                    std::string full_name)
            : RegBase<xlen_t>(pretty_name, module_name)
#ifdef LEGACY
            , register_(vrtlfi::pi::Signal<xlen_t>(vrtlfi::pi::SignalCapture::retrieve(module_name + "." + full_name),
                                                   static_cast<xlen_t>(-1) /*0xffffffffffffffffUL*/))
#endif
            , id_(id)
        {
        }

        int get_id() const { return id_; }

#ifdef LEGACY
        virtual xlen_t read(void) const override { return register_.read(); }
#else
        virtual xlen_t read(void) const override
        {
            svSetScope(svGetScopeFromName(RegBase<xlen_t>::get_module_name().c_str()));
            if constexpr (type_t == IP)
                return sv_read_PC();
            else if constexpr (type_t == GPR)
                return id_ == 0 ? 0 : sv_read_GPR(id_);
            else if constexpr (type_t == CSR)
                return sv_read_CSR(id_);
            else if constexpr (type_t == FPR && sizeof(xlen_t) == 8)
                return sv_read_FPR(id_);
            else if constexpr (type_t == PRIV && dpi_privilege_access)
                return sv_read_PRIV();
            else
                return 0;
        }
#endif
        virtual bool write(xlen_t const &data) override
        {
            svSetScope(svGetScopeFromName(RegBase<xlen_t>::get_module_name().c_str()));
            if constexpr (type_t == IP)
                sv_write_PC(data);
            else if constexpr (type_t == GPR)
                sv_write_GPR(id_, data);
            else if constexpr (type_t == CSR)
                sv_write_CSR(id_, data);
            else if constexpr (type_t == FPR && sizeof(xlen_t) == 8)
                sv_write_FPR(id_, data);
            else if constexpr (type_t == PRIV && dpi_privilege_access)
                sv_write_PRIV(data);
            else
                return false;
            return true;
        }
    };

    template <typename base_t>
    class SampleRegister : public MapRegister<base_t, UNDEF>
    {
      public:
        vrtlfi::pi::Signal<base_t> register_;
        SampleRegister(int id, std::string pretty_name, std::string module_name, std::string full_name)
            : MapRegister<base_t, UNDEF>(id, pretty_name, module_name, full_name)
            , register_(vrtlfi::pi::Signal<base_t>(vrtlfi::pi::SignalCapture::retrieve(module_name + "." + full_name),
                                                   static_cast<base_t>(-1) /*0xffffffffffffffffUL*/))
        {
        }
        bool write(base_t const &data) override { return false; }
        base_t read(void) const override { return register_.read(); }
    };

    struct RegisterDescription
    {
        int id;
        const char *name;
        const char *signal;
    };

    template <typename xlen_t, RegType type_t>
    using RegisterMap = std::map<int, MapRegister<xlen_t, type_t>>;

    // Keep architectural names and capture paths explicit: they need not agree
    // with the register ID (including legacy CSR aliases).
    template <typename xlen_t, RegType type_t>
    static RegisterMap<xlen_t, type_t> create_register_map(const std::string &module,
                                                           std::initializer_list<RegisterDescription> registers)
    {
        RegisterMap<xlen_t, type_t> result;
        for (const auto &reg : registers)
            result.emplace(reg.id, MapRegister<xlen_t, type_t>(reg.id, reg.name, module, reg.signal));
        return result;
    }

    template <typename xlen_t, RegType type_t>
    static RegisterMap<xlen_t, type_t> create_numbered_map(const std::string &module, const std::string &prefix,
                                                           int count = 32)
    {
        RegisterMap<xlen_t, type_t> result;
        for (int id = 0; id < count; ++id)
        {
            const auto name = prefix + std::to_string(id);
            result.emplace(id, MapRegister<xlen_t, type_t>(id, name, module, name));
        }
        return result;
    }

    static CtrlSignal create_signal(const std::string &module, const std::string &signal)
    {
        return CtrlSignal(vrtlfi::pi::SignalCapture::retrieve(module + "." + signal), 1);
    }
};

/************************************************************************
 * Virtual Struct for the VRTL                                          *
 ************************************************************************/
struct CPUStructBase
{
    CPUStructBase(void) = default;
    virtual ~CPUStructBase(void) = default;
};

template <typename xlen_t>
struct CPUStruct : public CPUStructBase
{
    using data_type = xlen_t;
    RefinementMap::MapRegister<xlen_t, RefinementMap::IP> IP;
    std::map<int, RefinementMap::MapRegister<xlen_t, RefinementMap::GPR>> GPR;
    std::map<int, RefinementMap::MapRegister<xlen_t, RefinementMap::CSR>> CSR;
    // Empty for cores without floating-point or exposed privilege state.
    std::map<int, RefinementMap::MapRegister<xlen_t, RefinementMap::FPR>> FPR;
    std::map<int, RefinementMap::MapRegister<xlen_t, RefinementMap::PRIV>> PRIV;
    // RefinementMap::CtrlSignal id_valid;
    // RefinementMap::CtrlSignal ex_ready;
    // RefinementMap::CtrlSignal wb_fw_we;
    // RefinementMap::MapRegister wb_fw_addr_reg;
    // RefinementMap::MapRegister wb_fw_data_reg;
    // RefinementMap::CtrlSignal alu_fw_we;
    // RefinementMap::MapRegister alu_fw_addr_reg;
    // RefinementMap::MapRegister alu_fw_data_reg;
    CPUStruct(RefinementMap::MapRegister<xlen_t, RefinementMap::IP> &&ip,
              std::map<int, RefinementMap::MapRegister<xlen_t, RefinementMap::GPR>> &&gprs,
              std::map<int, RefinementMap::MapRegister<xlen_t, RefinementMap::CSR>> &&csrs,
              std::map<int, RefinementMap::MapRegister<xlen_t, RefinementMap::FPR>> &&fprs = {},
              std::map<int, RefinementMap::MapRegister<xlen_t, RefinementMap::PRIV>> &&priv = {})
        : IP(ip)
        , GPR(gprs)
        , CSR(csrs)
        , FPR(fprs)
        , PRIV(priv)
    {
    }
    virtual ~CPUStruct(void) = default;
};

} // namespace fivp

#endif // __COMMON_MULTILEVEL_REFINEMENTMAP_HPP__
