// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file iss_terminate.hpp
/// @date 2023-09-02
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_MULTILEVEL_ISS_TERMINATE_HPP__
#define __COMMON_MULTILEVEL_ISS_TERMINATE_HPP__

#include "etiss/Plugin.h"
#include "etiss/IntegratedLibrary/InstructionSpecificAddressCallback.h"

#include <vector>
#include <memory>

#include "util/types.hpp"

namespace fivp
{

class FIVPCore;

struct ISS_RuntimeExitManager;

struct ISS_RuntimeExitManager : public etiss::CoroutinePlugin
{
    FIVPCore const &fivpcore_;

    struct AddressTerminatePlugin : public etiss::plugin::InstructionSpecificAddressCallback
    {
        struct address_occurence_t
        {
            uint64_t addr_;
            int occ_;
            RuntimeExitManager_type type_;
        } cfg_;
        bool triggered_{ false };

        bool has_fired(void) const { return triggered_; }
        uint64_t get_addr(void) const { return cfg_.addr_; }
        int get_occ(void) const { return cfg_.occ_; }
        RuntimeExitManager_type get_type(void) const { return cfg_.type_; }

        AddressTerminatePlugin(void) = delete;
        virtual ~AddressTerminatePlugin(void);
        AddressTerminatePlugin(uint64_t addr, RuntimeExitManager_type type, int occurrence);

        ////////////////////////////////////////////////////////////////////////////////////////////////
        /// \brief will be called when an added instruction address (aka program counter) is visited
        ///        when occurence counter is met we return true, which forces ETISS out of its JIT block
        ///        such that a SwitchSystemRoutine can continue handling the real switch
        bool callback(void) override;

        std::string _to_string(void) const;
    };

    std::vector<std::shared_ptr<AddressTerminatePlugin>> terminators_{};

    std::shared_ptr<ISS_RuntimeExitManager::AddressTerminatePlugin> add_terminator(
        uint64_t addr, RuntimeExitManager_type type = RuntimeExitManager_type::BREAK_EXIT_CONDITION_MET,
        int occurrence = 1);

    ////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief Co-routine exe-loop
    etiss::int32 execute(void) override;
    std::string _getPluginName(void) const override { return "ISS_RuntimeExitManager"; }

    ISS_RuntimeExitManager(FIVPCore const &fivpcore);
};

} // namespace fivp

#endif
