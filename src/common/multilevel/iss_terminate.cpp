// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file iss_terminate.cpp
/// @date 2023-09-02
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include "multilevel/iss_terminate.hpp"

#include "util/logging.hpp"

#include <algorithm>
#include "fivpcore.hpp"

namespace fivp
{

ISS_RuntimeExitManager::AddressTerminatePlugin::AddressTerminatePlugin(uint64_t addr, RuntimeExitManager_type type,
                                                                       int occurrence)
    : cfg_{ .addr_ = addr, .occ_ = occurrence, .type_ = type }
{
    addCallbackAddress(cfg_.addr_);
}

ISS_RuntimeExitManager::AddressTerminatePlugin::~AddressTerminatePlugin(void)
{
    removeCallbackAddress(cfg_.addr_);
}

bool ISS_RuntimeExitManager::AddressTerminatePlugin::callback(void)
{
    --cfg_.occ_;
    if (cfg_.occ_ <= 0)
    {
        util::logging::LOG_WARNING(_to_string());
        util::logging::LOG_DEBUG("AddressTerminatePlugin triggered [", TO_HEXSTR_0x64(cfg_.addr_), "]");
        triggered_ = true;
        return true; // this forces ETISS out of the current block which will trigger syncs and co-routines
    }
    return false;
}

std::string ISS_RuntimeExitManager::AddressTerminatePlugin::_to_string(void) const
{
    return pf::util::concatenate("ADDR(", TO_HEXSTR_0x064(cfg_.addr_), "), OCC(", std::to_string(cfg_.occ_), "), TYPE(",
                                 cfg_.type_._to_string(), ")");
}

std::shared_ptr<ISS_RuntimeExitManager::AddressTerminatePlugin> ISS_RuntimeExitManager::add_terminator(
    uint64_t addr, RuntimeExitManager_type type, int occurrence)
{
    auto existing_iter = std::find_if(terminators_.begin(), terminators_.end(),
                                      [addr](auto const &it) { return it->get_addr() == addr; });
    if (existing_iter == terminators_.end())
    {
        // add a new Terminator
        auto up = std::make_shared<AddressTerminatePlugin>(addr, type, occurrence);
        util::logging::LOG_INFO("ISS_RuntimeExitManager new Terminator [", up->_to_string(), "]");
        terminators_.push_back(up);
        return up;
    }
    else
    {
        // *I'll be back* - Terminator exists so just update
        (*existing_iter)->cfg_.occ_ = occurrence;
        (*existing_iter)->cfg_.type_ = type;
        util::logging::LOG_INFO("ISS_RuntimeExitManager update Terminator [", (*existing_iter)->_to_string(), "]");
        return *existing_iter;
    }
}

etiss::int32 ISS_RuntimeExitManager::execute(void)
{
    // first check activity on address exits managers
    for (auto iter = terminators_.begin(); iter != terminators_.end();)
    {
        if ((*iter)->has_fired())
        {
            const auto type = (*iter)->get_type();
            iter = terminators_.erase(iter);
            if (type == +RuntimeExitManager_type::BREAK_EXIT_CONDITION_MET)
            {
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::RUNTIME_EXIT_MANAGER_PROGRAM_COUNTER_DECODE);
                return etiss::RETURNCODE::CPUFINISHED; // CPUTERMINATED;
            }
        }
        else
        {
            ++iter;
        }
    }

    // now check whether we exceeded time by simply invoking fivpcore check runtime conditions, but we only check for
    // max cycle count and errors.
    auto rtem_ret = fivpcore_.check_runtime_exit();
    if (types::is_error(rtem_ret))
    {
        return etiss::RETURNCODE::GENERALERROR;
    }
    else if (rtem_ret == +RuntimeExitManager_type::BREAK_TIME_OUT)
    {
        return etiss::RETURNCODE::CPUFINISHED; // CPUTERMINATED;
    }

    return etiss::RETURNCODE::NOERROR;
}

ISS_RuntimeExitManager::ISS_RuntimeExitManager(FIVPCore const &fivpcore)
    : fivpcore_(fivpcore)
{
}

} // namespace fivp
