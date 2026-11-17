// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file switch_system.hpp
/// @date 2023-04-12
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_MULTILEVEL_SWITCH_SYSTEM_HPP__
#define __COMMON_MULTILEVEL_SWITCH_SYSTEM_HPP__

#include "etiss/Plugin.h"
#include "etiss/IntegratedLibrary/InstructionSpecificAddressCallback.h"

#include <iostream>
#include <fstream>
#include <systemc>
#include <sstream>
#include <filesystem>

#include <boost/lexical_cast.hpp>

namespace fivp
{

class FIVPCore;
class CpuMultiplexerBehavior;

struct uid_data_t
{
    unsigned long long uid_{};
    unsigned long pc_{};
    unsigned long occurence_{};
    unsigned long long time_ps_{};
};

struct uid_entry_t : public uid_data_t
{
    static uid_entry_t _from_str_vector(std::vector<std::string> const &init_vec)
    {
        auto uid = boost::lexical_cast<unsigned long long>(init_vec[0]);
        auto pc = boost::lexical_cast<unsigned long>(init_vec[1]);
        auto occurence = boost::lexical_cast<unsigned long>(init_vec[2]);
        auto time_ps = boost::lexical_cast<unsigned long long>(init_vec[3]);
        uid_entry_t ret{ uid, pc, occurence, time_ps };
        return ret;
    }

    std::string _self(void) const
    {
        std::stringstream ret;
        ret << uid_ << "," << pc_ << "," << occurence_ << "," << time_ps_ /* << "," << sc_time_ps_ */;
        return ret.str();
    }
    ///////////////////////////////////////////////////////////////////////
    /// \brief Overloaded operator for stream access of class (reference)
    friend std::ostream &operator<<(std::ostream &os, const uid_entry_t &obj)
    {
        os << obj._self();
        return os;
    }
    uid_entry_t const &operator=(uid_data_t const &obj)
    {
        uid_ = obj.uid_;
        pc_ = obj.pc_;
        occurence_ = obj.occurence_;
        time_ps_ = obj.time_ps_;
        return *this;
    }
};

struct SwitchSystemAddressCallback : public etiss::plugin::InstructionSpecificAddressCallback
{
    std::list<unsigned long> cro_ids_{};
    uid_entry_t fault_uid_;
    uid_entry_t switch_uid_;
    ////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief Parse a switch reference object to calculate and initialize the switch callback system
    /// \param sro_fpath string containing the file path to the switch reference object
    /// \param fault_uid unique instruction identifier (uid) of the fault injection point
    /// \param (optional, default=1000) warm_up penalty if fault_uid < warmup_penalty we immediately switch uid=0
    /// \return != 0 if error
    int parse_sro_csv(std::string const &sro_fpath, unsigned long long fault_uid, unsigned int warmup_penalty);
    ////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief Parse a switch reference object to calculate and initialize the switch callback system
    /// \param sro_fpath string containing the file path to the switch reference object
    /// \param fault_pc Program counter of the fault injection
    /// \param fault_pc_occurence Counter of the program counter (will be used to construct the unique id for injection
    /// and switch) \param (optional, default=1000) warm_up penalty if fault_uid < warmup_penalty we immediately switch
    /// uid=0 \return != 0 if error
    int parse_sro_csv(std::string const &sro_fpath, unsigned long fault_pc, unsigned long long fault_pc_occurence,
                      unsigned int warmup_penalty);
    ////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief Parse a switch reference object to calculate and initialize the switch callback system
    /// \param sro_fpath string containing the file path to the switch reference object
    /// \param fault_pc Program counter of the fault injection
    /// \param fault_pc_occurence Counter of the program counter (will be used to construct the unique id for injection
    /// and switch) \param (optional, default=1000) warm_up penalty if fault_uid < warmup_penalty we immediately switch
    /// uid=0 \return != 0 if error
    int parse_sro_bin(std::string const &sro_fpath, unsigned long fault_pc, unsigned long long fault_pc_occurence,
                      unsigned int warmup_penalty);
    ////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief Parse a switch reference object to calculate and initialize the switch callback system
    /// \param sro_fpath string containing the file path to the switch reference object
    /// \param fault_uid unique instruction identifier (uid) of the fault injection point
    /// \param (optional, default=1000) warm_up penalty if fault_uid < warmup_penalty we immediately switch uid=0
    /// \return != 0 if error
    int parse_binSRO_forUID(std::string const &sro_fpath, unsigned long long fault_uid, uid_entry_t &out);
    ////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief Parse a switch reference object to calculate and initialize the switch callback system
    /// \param sro_fpath string containing the file path to the switch reference object
    /// \param fault_pc Program counter of the fault injection
    /// \param fault_pc_occurence Counter of the program counter (will be used to construct the unique id for injection
    /// and switch) \param (optional, default=1000) warm_up penalty if fault_uid < warmup_penalty we immediately switch
    /// uid=0
    /// \return != 0 if error
    int parse_sro(std::string const &sro_fpath, unsigned long fault_pc, unsigned long long fault_pc_occurence,
                  unsigned int warmup_penalty = 10);
    ////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief Parse a checkpoint reference path to calculate and initialize the switch callback system
    /// \param cro_fpath string containing the file path to the checkpoint reference objects (<cro_fpath>/{
    /// faultyRTL_cpu.bin, referenceRTL_cpu.bin, memory.bin})
    /// \param fault_pc Program counter of the fault injection
    /// \param fault_pc_occurence Counter of the program counter (will be used to construct the unique id for injection
    /// \return != 0 if error
    int parse_cro_bin(std::string const &cro_fpath, unsigned long fault_pc, unsigned long long fault_pc_occurence,
                      uint64_t boot_address = 0x80000080);
    ////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief Parse a checkpoint reference path to calculate and initialize the switch callback system
    /// \param cro_fpath string containing the file path to the checkpoint reference objects (<cro_fpath>/{
    /// faultyRTL_cpu.bin, referenceRTL_cpu.bin, memory.bin})
    /// \param inj_clock_cycle Program counter of the fault injection
    /// \return != 0 if error
    int parse_cro_bin(std::string const &cro_fpath, unsigned long long inj_clock_cycle);
    int retrieve_checkpoint_id(std::filesystem::path cro_dirpath, long long &checkpoint_id) const;

    int init_cro_refrun(uint64_t boot_address = 0x80000080);

    unsigned long occurence_{ 1 };
    bool occurence_satisfied(void) const { return occurence_ == 0; }

    ////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief will be called when an added instruction address (aka program counter) is visited
    ///        when occurence counter is met we return true, which forces ETISS out of its JIT block
    ///        such that a SwitchSystemRoutine can continue handling the real switch
    bool callback(void) override;
};

struct SwitchSystemRoutine : public etiss::CoroutinePlugin
{
    fivp::FIVPCore const &fivpcore_;
    std::shared_ptr<SwitchSystemAddressCallback const> sws_;
    CpuMultiplexerBehavior &mux_;

    ////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief Co-routine exe-loop
    etiss::int32 execute(void) override;

    SwitchSystemRoutine(CpuMultiplexerBehavior &mux, std::shared_ptr<SwitchSystemAddressCallback const> sws,
                        fivp::FIVPCore const &fivpcore);
    std::string _getPluginName(void) const override { return "SwitchSystemRoutine"; }
};

struct SwitchSystemReferenceCallback : public etiss::TranslationPlugin
{
    const bool write_binary_;
    std::string out_fpath_;
    std::ofstream out_;

    SwitchSystemReferenceCallback(std::string out_fpath = "")
        : out_fpath_(out_fpath)
        , write_binary_(out_fpath.find(".csv") == std::string::npos ? true : false)
    {
    }
    virtual ~SwitchSystemReferenceCallback(void) = default;
    virtual void initCodeBlock(etiss::CodeBlock &block) const override;
    virtual void finalizeInstrSet(etiss::instr::ModedInstructionSet &) const override;

    virtual etiss::int32 call_on_entry();
    std::string _getPluginName(void) const override { return "SwitchSystemReferenceCallback"; }
};

} // namespace fivp

#endif // __COMMON_MULTILEVEL_SWITCH_SYSTEM_HPP__
