// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

#include "plugin/runtime.hpp"
#include <algorithm>
#include <limits>
#include <sstream>

namespace pf::plugin
{

RuntimeMonitor::RuntimeManagerConfig::RuntimeManagerConfig()
{
    set("mode", ""); // Legacy: instruction_data or program_count.
    set("break", 0x00100073);
    set("max_cycles", std::numeric_limits<uint64_t>::max());
    set("break_idata", "");
    set("break_addrs", "");
}

RuntimeMonitor::RuntimeMonitor(const std::string &name, ProxyFabric const *pf, const util::Config &loadcfg,
                               std::filesystem::path output_path)
    : Plugin(name, pf, loadcfg.getSubConfig(name), output_path)
{
    RuntimeManagerConfig config;
    config.update_existing(loadcfg.getSubConfig(name_));
    max_cycles_ = config.get<uint64_t>("max_cycles");

    auto parse_breaks = [](const std::string &text)
    {
        std::list<uint64_t> values;
        std::istringstream input(text);
        std::string entry;
        while (std::getline(input, entry, ';'))
        {
            if (!entry.empty())
                values.push_back(util::lexical_cast<uint64_t>(entry));
        }
        return values;
    };
    instruction_data_breaks_ = parse_breaks(config.get("break_idata"));
    program_counter_breaks_ = parse_breaks(config.get("break_addrs"));

    const auto mode = config.get("mode");
    if (mode == "instruction_data")
        instruction_data_breaks_.push_back(config.get<uint64_t>("break"));
    else if (mode == "program_count")
        program_counter_breaks_.push_back(config.get<uint64_t>("break"));
}

Plugin::ret_t RuntimeMonitor::init()
{
    raw_data_state_ = RuntimeExitManager_Exception_type::NONE;
    return RET::OK;
}

bool RuntimeMonitor::check_instruction(uint64_t data, bool log_decode)
{
    if (std::find(instruction_data_breaks_.begin(), instruction_data_breaks_.end(), data) ==
        instruction_data_breaks_.end())
        return false;
    if (log_decode)
        log(util::concatenate(name_, "(IDATA except) id.idata:=", TO_HEXSTR_0x032(data), "\n"));
    raw_data_state_ = RuntimeExitManager_Exception_type::INSTRUCTION_DATA_DECODE;
    return true;
}

bool RuntimeMonitor::check_pc(uint64_t pc, bool log_decode)
{
    if (std::find(program_counter_breaks_.begin(), program_counter_breaks_.end(), pc) == program_counter_breaks_.end())
        return false;
    if (log_decode)
        log(util::concatenate(name_, " (IADDR except) id.pc:=", TO_HEXSTR_0x032(pc), "\n"));
    raw_data_state_ = RuntimeExitManager_Exception_type::PROGRAM_COUNTER_DECODE;
    return true;
}

bool RuntimeMonitor::check_cycle_limit(uint64_t cycle, bool log_decode)
{
    if (cycle < max_cycles_)
        return false;
    if (log_decode)
        log(util::concatenate(name_, " (max. cycles except)\n"));
    raw_data_state_ = RuntimeExitManager_Exception_type::CLOCK_CYCLE_COUNTER;
    return true;
}

} // namespace pf::plugin
