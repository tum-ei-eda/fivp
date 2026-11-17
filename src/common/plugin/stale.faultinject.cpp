// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file faultinject.cpp
/// @date 2021-05-27
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "plugin/faultinject.hpp"
#include <stdlib.h>

#include <boost/lexical_cast.hpp>
#include <vector>
#include <algorithm>
#include <numeric>

#include "proxyfabric.hpp"

namespace vrtlfi
{

namespace plugin
{

pf::plugin::Plugin::ret_t FaultInject::init(void)
{
    return Plugin::RET::OK;
}

pf::plugin::Plugin::ret_t FaultInject::eval(uint64_t cycle, bool debug)
{
    if (joblist_.size() == 0)
    {
        return Plugin::RET::SELF_REMOVE;
    }
    else
    {
        joblist_.erase(
            std::remove_if(joblist_.begin(), joblist_.end(),
                           [this, cycle](auto &job)
                           {
                               Job::action_t res = job->notify(cycle);
                               switch (res)
                               {
                               case Job::ACTION::STOP:
                                   log(pf::util::concatenate(
                                       boost::lexical_cast<std::string>(cycle), ":", stringify(res),
                                       " #inj: ", boost::lexical_cast<std::string>(job->get_nmb_injections()), '\n'));
                                   break;
                               case Job::ACTION::NONE:
                                   break;
                               default:
                                   log(pf::util::concatenate(boost::lexical_cast<std::string>(cycle), ":",
                                                             stringify(res), '\n'));
                               }
                               return (res == Job::ACTION::WITHDRAW);
                           }),
            joblist_.end());
    }
    return Plugin::RET::OK;
}

pf::plugin::Plugin::ret_t FaultInject::final(uint64_t cycle)
{
    return Plugin::RET::OK;
}

FaultInject::FaultInjectConfig::FaultInjectConfig(void)
{
    set("targets", "");   // {id(<number>), n(<name>) | next ...}
    set("types", "");     // {flip, stuck-at, biased-set, biased-reset | next ...}
    set("schedules", ""); // {cycle,pc}({[<begin>:<end>],<spot>, combination of those} | next ...)
    set("fields", "");    // {[from:downto], bit-number, combination of those | next ...}
    set("values", "");    // {[from:downto], bit-number, combination of those | next ...}
}

FaultInject::FaultInject(const std::string &name, pf::ProxyFabric const *pf, const pf::util::Config &loadcfg,
                         const td::TD_API &td, std::filesystem::path output_path)
    : Plugin(name, pf, loadcfg.getSubConfig(name), output_path)
    , td_(td)
{

    FaultInjectConfig config;
    config.update_existing(loadcfg.getSubConfig(name_));

    auto targets = fivp::util::split_inistring(config.get<std::string>("targets"), ";");
    auto types = fivp::util::split_inistring(config.get<std::string>("types"), ";");
    auto schedules = fivp::util::split_inistring(config.get<std::string>("schedules"), ";");
    auto fields = fivp::util::split_inistring(config.get<std::string>("fields"), ";");

    std::vector<std::string> fields_values{};
    try
    {
        fields_values = fivp::util::split_inistring(config.get<std::string>("values"), ";");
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
        exit(EXIT_FAILURE);
    }

    for (int index = 0; index < targets.size(); ++index)
    {
        if (targets[index] != "")
        {
            int tid = td_.get_EntryArrayIndex(targets[index].c_str());
            if (tid < 0)
            {
                // invalid configuration: specified target name unknown to dictionary
                log(pf::util::concatenate("E(", name_, "): specified target name unknown to dictionary -\"",
                                          targets[index], "\"\n"));
                exit(EXIT_FAILURE);
            }
            auto x = std::make_unique<Job>();
            if (x->parse_ini(td_, targets[index], types[index], schedules[index], fields[index], fields_values[index]) <
                0)
            {
                log(pf::util::concatenate("E(", name_, "): specified target configuration faulty -\"", targets[index],
                                          "\"\n"));
                exit(EXIT_FAILURE);
            }
            log(x->str());
            joblist_.push_back(std::move(x));
        }
    }
}

int FaultInject::Job::parse_ini(const vrtlfi::td::TD_API &td, const std::string &name_str, const std::string &type_str,
                                const std::string &schedule_str, const std::string &field_str,
                                const std::string &field_value_str)
{

    // get target

    if (target_ = td.get_target(name_str.c_str()))
    {

        // parse injection type
        if (type_str == "flip")
        {
            type_ = INJ_TYPE::BITFLIP;
        }
        else if (type_str == "set")
        {
            type_ = INJ_TYPE::BIASED_S;
        }
        else if (type_str == "reset")
        {
            type_ = INJ_TYPE::BIASED_R;
        }
        else if (type_str == "assign")
        {
            type_ = INJ_TYPE::ASSIGN;
        }
        else
        { // unknown injection type
            return -1;
        }

        // parse schedule
        uint64_t start = 0, stop = 0, swap;
        auto schedule = fivp::util::split_inistring(schedule_str, ",");
        for (const auto &it : schedule)
        {
            auto interval = fivp::util::split_inistring(it, ":");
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
            schedule_[start] = ACTION::START;
            schedule_[stop] = ACTION::STOP;
        }
        if (schedule_.rbegin() != schedule_.rend())                      // non-empty!
            schedule_[schedule_.rbegin()->first + 1] = ACTION::WITHDRAW; // insert a withdraw, i.e. "Job done"

        // parse injection field(s)
        size_t from = 0, to = 0;
        auto fields = fivp::util::split_inistring(field_str, ",");
        for (const auto &it : fields)
        {
            auto interval = fivp::util::split_inistring(it, ":");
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
    if (type_ != INJ_TYPE::ASSIGN)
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

FaultInject::Job::action_t FaultInject::Job::notify(uint64_t event)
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
        schedule_.erase(act->first); // remove action from schedule
    }
    if (__UNLIKELY(active_ == true))
    {
        target_->reset_cntr(); // make sure the next cycle can inject again
    }
    return ret;
}

std::string FaultInject::Job::str(void)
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

int FaultInject::Job::verify_injection(void)
{
    if (target_ == nullptr)
    {
        return 0;
    }
    std::vector<int> counters = target_->get_cntr();
    nmb_injections_ = std::accumulate(counters.begin(), counters.end(), 0);
    return nmb_injections_;
}

} // namespace plugin

std::string stringify(INJ_TYPE_t x)
{
    using ns = INJ_TYPE;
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

std::string stringify(plugin::FaultInject::Job::action_t x)
{
    using ns = plugin::FaultInject::Job::ACTION;
    switch (x)
    {
    case ns::START:
        return "START";
    case ns::STOP:
        return "STOP";
    case ns::WITHDRAW:
        return "WITHDRAW";
    default:
        return "";
    }
}

} // namespace vrtlfi
