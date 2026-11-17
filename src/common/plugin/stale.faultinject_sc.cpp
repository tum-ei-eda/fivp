// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file faultinject_sc.cpp
/// @date 2023-03-28
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "plugin/faultinject_sc.hpp"
#include <stdlib.h>

#include <boost/lexical_cast.hpp>
#include <vector>
#include <algorithm>
#include <numeric>

#include "proxyfabric.hpp"

#include "fivpcore.hpp"

namespace fivp
{

namespace plugin
{

FaultInject::FaultInject(const std::string &name, fivp::FIVPCore const &fivpcore, ::pf::util::Config const &loadcfg,
                         std::filesystem::path output_path)
    : Plugin(name, nullptr, loadcfg.getSubConfig(name), output_path)
    , fivpcore_(fivpcore)
{
}

FaultInject::FaultInjectConfig::FaultInjectConfig(void)
{
    set("targets", "");   // {id(<number>), n(<name>) | next ...}
    set("types", "");     // {flip, stuck-at, biased-set, biased-reset | next ...}
    set("schedules", ""); // {cycle,pc}({[<begin>:<end>],<spot>, combination of those} | next ...)
    set("fields", "");    // {[from:downto], bit-number, combination of those | next ...}
    set("values", "");    // {[from:downto], bit-number, combination of those | next ...}
}

FaultInjectISS::FaultInjectISS(const std::string &name, fivp::FIVPCore const &fivpcore, pf::util::Config const &loadcfg,
                               std::filesystem::path output_path)
    : FaultInject(name, fivpcore, loadcfg, output_path)
{
    // do some etiss stuff here
    // UNUSED
}

int FaultInjectRTLAbsolute::connect_API(std::shared_ptr<vrtlfi::td::TD_API const> td, pf::util::Config const &loadcfg)
{
    FaultInjectConfig config;
    config.update_existing(loadcfg.getSubConfig(name_));

    auto targets = util::split_inistring(config.get<std::string>("targets"), ";");
    auto types = util::split_inistring(config.get<std::string>("types"), ";");
    auto schedules = util::split_inistring(config.get<std::string>("schedules"), ";");
    auto fields = util::split_inistring(config.get<std::string>("fields"), ";");

    std::vector<std::string> fields_values{};
    try
    {
        fields_values = util::split_inistring(config.get<std::string>("values"), ";");
    }
    catch (const std::exception &e)
    {
        std::cout << "values undefined: " << e.what() << std::endl;
        for (const auto &it : fields)
            fields_values.push_back(""); // todo this is quite hacky...
    }

    if (((int)targets.size() - (int)types.size() + (int)schedules.size() - (int)fields.size()) != 0)
    {
        // invalid configuration: unequal configuration component vectors
        log(pf::util::concatenate("E(", name_, "): unequal configuration vectors\n"));
        return -1;
    }

    for (int index = 0; index < targets.size(); ++index)
    {
        if (targets[index] != "")
        {
            int tid = td_->get_EntryArrayIndex(targets[index].c_str());
            if (tid < 0)
            {
                // invalid configuration: specified target name unknown to dictionary
                log(pf::util::concatenate("E(", name_, "): specified target name unknown to dictionary -\"",
                                          targets[index], "\"\n"));
                return -1;
            }
            auto x = std::make_unique<Job>();
            if (x->parse_ini(*td_, targets[index], types[index], schedules[index], fields[index],
                             fields_values[index]) < 0)
            {
                log(pf::util::concatenate("E(", name_, "): specified target configuration faulty -\"", targets[index],
                                          "\"\n"));
                return -1;
            }
            log(x->str());
            joblist_.push_back(std::move(x));
        }
    }
    return 0;
}

FaultInjectRTL::FaultInjectRTL(std::string const &name, fivp::FIVPCore const &fivpcore, pf::util::Config const &loadcfg,
                               std::shared_ptr<vrtlfi::td::TD_API const> td, std::filesystem::path output_path)
    : sc_core::sc_module(name.c_str())
    , FaultInject(name, fivpcore, loadcfg, output_path)
    , td_(td)
{
    SC_THREAD(injection_process);
}

FaultInjectRTLAbsolute::FaultInjectRTLAbsolute(std::string const &name, fivp::FIVPCore const &fivpcore,
                                               ::pf::util::Config const &loadcfg,
                                               std::shared_ptr<vrtlfi::td::TD_API const> td,
                                               std::filesystem::path output_path)
    : FaultInjectRTL(name, fivpcore, loadcfg, td, output_path)
{
    if (connect_API(td, loadcfg) != 0)
    {
        std::cerr << "FaultInject: Failed to connect vRTLmod API. See `fi.txt` for details." << std::endl;
        exit(EXIT_FAILURE);
    }
}

void FaultInjectRTLAbsolute::injection_process(void)
{
    while (joblist_.size() != 0)
    {
        auto job = std::move(joblist_.front());

        while (job->schedule_.size() != 0)
        {
            sc_time freq_ = fivpcore_.get_frequency();
            sc_time current_time = fivpcore_.get_time<sc_time>();

            auto &first_action_schedule = job->schedule_.front().first;

            sc_time action_time = freq_ * first_action_schedule;
            wait(action_time - current_time);

            while (job->notify(fivpcore_.get_time<cc_t>()) != Job::ACTION::WITHDRAW)
            {
                wait(freq_);
            }
        }
        // joblist_.erase(job);
    }
}

int FaultInjectRTLAbsolute::Job::parse_ini(const vrtlfi::td::TD_API &td, const std::string &name_str,
                                           const std::string &type_str, const std::string &schedule_str,
                                           const std::string &field_str, const std::string &field_value_str)
{
    // get target
    if (target_ = td.get_target(name_str.c_str()))
    {
        // parse injection type
        if (type_str == "flip")
        {
            type_ = vrtlfi::INJ_TYPE::BITFLIP;
        }
        else if (type_str == "set")
        {
            type_ = vrtlfi::INJ_TYPE::BIASED_S;
        }
        else if (type_str == "reset")
        {
            type_ = vrtlfi::INJ_TYPE::BIASED_R;
        }
        else if (type_str == "assign")
        {
            type_ = vrtlfi::INJ_TYPE::ASSIGN;
        }
        else
        { // unknown injection type
            return -1;
        }

        // parse schedule
        uint64_t start = 0, stop = 0, swap;
        auto schedule = util::split_inistring(schedule_str, ",");
        for (const auto &it : schedule)
        {
            auto interval = util::split_inistring(it, ":");
            switch (interval.size())
            {
            case 1:
                start = boost::lexical_cast<uint64_t>(interval[0]);
                stop = start + 1;
                break;
            case 2:
                start = boost::lexical_cast<uint64_t>(interval[0]);
                stop = boost::lexical_cast<uint64_t>(interval[1]);
                if (start > stop)
                {
                    swap = start;
                    start = stop;
                    stop = swap;
                }
                else if (start == stop)
                {
                    stop = start + 1;
                }
                break;
            default:
                return -2;
                break;
            }
            schedule_.push_back({ start, ACTION::START });
            schedule_.push_back({ stop, ACTION::STOP });
            // schedule_[start] = ACTION::START;
            // schedule_[stop] = ACTION::STOP;
        }
        if (schedule_.rbegin() != schedule_.rend()) // non-empty!
        {
            // schedule_[schedule_.rbegin()->first + 1] = ACTION::WITHDRAW; // insert a withdraw, i.e. "Job done"
            schedule_.push_back({ schedule_.rbegin()->first + 1, ACTION::WITHDRAW });
        }
        auto cmpsch = [](auto const &a, auto const &b) { return (a.first < b.first); };
        schedule_.sort(cmpsch);

        // parse injection field(s)
        size_t from = 0, to = 0;
        auto fields = util::split_inistring(field_str, ",");
        for (const auto &it : fields)
        {
            auto interval = util::split_inistring(it, ":");
            switch (interval.size())
            {
            case 1:
                from = boost::lexical_cast<unsigned int>(interval[0]);
                bits_.push_back(from);
                break;
            case 2:
                from = boost::lexical_cast<unsigned int>(interval[0]);
                to = boost::lexical_cast<unsigned int>(interval[1]);
                if (from <= to)
                { // vector <from> "upto" <to>
                    for (int i = from; i <= to; ++i)
                    {
                        bits_.push_back(i);
                    }
                }
                else
                { // vector <from> "downto" <to>
                    for (int i = to; i <= from; ++i)
                    {
                        bits_.push_back(i);
                    }
                }
                break;
            default:
                return -2;
                break;
            }
        }
    }
    else
    {
        return -1;
    }
    // prepare injections
    if (type_ != vrtlfi::INJ_TYPE::ASSIGN)
    {
        if (td.prep_inject(*target_, bits_, type_) != 0)
        {
            return -3;
        }
    }
    else
    {
        unsigned long long value;
        try
        {
            value = pf::util::lexical_cast<unsigned long long, std::string>(field_value_str);
        }
        catch (std::exception &e)
        {
            std::cout << e.what() << "value string: " << field_value_str;
        }

        std::map<unsigned, bool> bit_assign_map{};
        std::sort(bits_.begin(), bits_.end());
        int k = 0;
        for (const auto &bit : bits_)
        {
            bit_assign_map[bit] = bool((value >> k) & 0x1);
            std::cout << "bit" << bit << " <= " << bit_assign_map[bit] << " | value:" << value << std::endl;
            ++k;
        }
        td.prep_value_inject(*target_, bit_assign_map);
    }

    return 0;
}

FaultInjectRTLAbsolute::Job::action_t FaultInjectRTLAbsolute::Job::notify(uint64_t event)
{
    action_t ret = ACTION::NONE;

    auto act = schedule_.begin();
    if (__UNLIKELY(act->first <= event))
    { // perform a new action
        ret = act->second;
        switch (act->second)
        {
        case ACTION::START:
            target_->arm();
            active_ = true;
            break;
        case ACTION::STOP:
            verify_injection();
            target_->disarm();
            active_ = false;
            break;
        case ACTION::WITHDRAW:
            active_ = false;
            break;
        }
        schedule_.erase(act); // remove action from schedule
    }
    if (__UNLIKELY(active_ == true))
    {
        target_->reset_cntr(); // make sure the next cycle can inject again
    }
    return ret;
}

std::string FaultInjectRTLAbsolute::Job::str(void)
{
    auto x = pf::util::concatenate(target_->get_name(), ":", stringify(type_));
    for (const auto &it : bits_)
    {
        x = pf::util::concatenate(x, "[", boost::lexical_cast<std::string>(it), "]");
    }
    x = pf::util::concatenate(x, " - ");
    for (auto const &it : schedule_)
    {
        x = pf::util::concatenate(x, "{", boost::lexical_cast<std::string>(it.first), ",", stringify(it.second), "}");
    }
    return x;
}

int FaultInjectRTLAbsolute::Job::verify_injection(void)
{
    if (target_ == nullptr)
    {
        return 0;
    }
    std::vector<int> counters = target_->get_cntr();
    nmb_injections_ = std::accumulate(counters.begin(), counters.end(), 0);
    return nmb_injections_;
}

/////////////////////////////////////////////////////// FaultInjectCycleAbsolute
pf::plugin::Plugin::ret_t FaultInjectRTLAbsolute::eval(uint64_t cycle, bool debug)
{
    if (joblist_.size() == 0)
    {
        return Plugin::RET::SELF_REMOVE;
    }
    return Plugin::RET::OK;
}

unsigned long FaultInjectRTLAbsolute::get_time_earliest_action(void) const
{
    // maybe optimize the search here, reverse, etc.
    unsigned long found_cycle = -1;
    for (auto const &job : joblist_)
    {
        auto func = [&](std::pair<unsigned long, Job::action_t> const &entry) -> bool
        {
            found_cycle = (entry.first <= found_cycle) ? entry.first : found_cycle;
            return true;
        };
        job->foreach_scheduleentry(func);
    }
    return found_cycle;
}

unsigned long FaultInjectRTLAbsolute::get_time_latest_action(void) const
{
    // maybe optimize the search here, reverse, etc.
    unsigned long found_cycle = 0;
    for (auto const &job : joblist_)
    {
        auto func = [&](std::pair<unsigned long, Job::action_t> const &entry) -> bool
        {
            found_cycle = (entry.first >= found_cycle) ? entry.first : found_cycle;
            return true;
        };
        job->foreach_scheduleentry(func);
    }
    return found_cycle;
}

/////////////////////////////////////////////////////// FaultInjectCycleRelative

FaultInjectRTLRelative::FaultInjectRTLRelative(std::string const &name, fivp::FIVPCore const &fivpcore,
                                               ::pf::util::Config const &loadcfg,
                                               std::shared_ptr<vrtlfi::td::TD_API const> td,
                                               std::filesystem::path output_path)
    : FaultInjectRTL(name, fivpcore, loadcfg, td, output_path)
{
    // Faults are triggered from fivpcore_ after a switch down.
}

pf::plugin::Plugin::ret_t FaultInjectRTLRelative::eval(uint64_t cycle, bool debug)
{
    return Plugin::RET::OK;
}

unsigned long FaultInjectRTLRelative::get_time_earliest_action(void) const
{
    // maybe optimize the search here, reverse, etc.
    unsigned long found_cycle = -1;
    /*
    for (auto const &job : joblist_)
    {
        auto func = [&](std::pair<unsigned long, Job::action_t> const &entry) -> bool
        {
            found_cycle = (entry.first <= found_cycle) ? entry.first : found_cycle;
            return true;
        };
        job->foreach_scheduleentry(func);
    }
    */
    return found_cycle;
}

unsigned long FaultInjectRTLRelative::get_time_latest_action(void) const
{
    // maybe optimize the search here, reverse, etc.
    unsigned long found_cycle = 0;
    /*
    for (auto const &job : joblist_)
    {
        auto func = [&](std::pair<unsigned long, Job::action_t> const &entry) -> bool
        {
            found_cycle = (entry.first >= found_cycle) ? entry.first : found_cycle;
            return true;
        };
        job->foreach_scheduleentry(func);
    }
    */
    return found_cycle;
}

void FaultInjectRTLRelative::injection_process(void)
{
    while (true)
    {
        wait(-1);
    }
}

} // namespace plugin

std::string stringify(vrtlfi::INJ_TYPE_t x)
{
    using ns = vrtlfi::INJ_TYPE;
    switch (x)
    {
    case ns::BITFLIP:
        return "flip";
    case ns::BIASED_R:
        return "reset";
    case ns::BIASED_S:
        return "set";
    default:
        return "";
    }
}

std::string stringify(plugin::FaultInjectRTLAbsolute::Job::action_t x)
{
    using ns = plugin::FaultInjectRTLAbsolute::Job::ACTION;
    switch (x)
    {
    case ns::START:
        return "START";
    case ns::STOP:
        return "STOP";
    case ns::WITHDRAW:
        return "WITHDRAW";
    default:
        return "undefined";
    }
}

} // namespace fivp
