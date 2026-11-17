// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file faultinject_sc.hpp
/// @date 2023-03-29
/// @brief fault injection plugin (SystemC based)
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_PLUGIN_FAULTINJECT_SC_HPP__
#define __COMMON_PLUGIN_FAULTINJECT_SC_HPP__

#include <systemc>
using namespace sc_core;
using namespace sc_dt;

#include "util/utility.hpp"
#include "plugin/plugin.hpp"
#include "util/config.hpp"

#include <memory>
#include <list>
#include "enum.h"

#include "targetdictionary.hpp"

// forwards
namespace pf
{
class ProxyFabric;
}

namespace fivp
{
class FIVPCore;
}

namespace fivp
{
namespace plugin
{

////////////////////////////////////////////////////////////////////////////////////////////////////
/// \brief fault injection FIVP plugin base class
class FaultInject : public ::pf::plugin::Plugin
{
  protected:
    struct FaultInjectConfig final : public ::pf::plugin::Plugin::PluginConfig
    {
        FaultInjectConfig(void);
    };
    fivp::FIVPCore const &fivpcore_;

  public:
    virtual unsigned long get_time_earliest_action(void) const = 0;
    virtual unsigned long get_time_latest_action(void) const = 0;
    virtual unsigned long jobs_applied(void) const = 0;

    FaultInject(const std::string &name, fivp::FIVPCore const &fivpcore, ::pf::util::Config const &loadcfg,
                std::filesystem::path output_path = "");
};

class FaultInjectISS : public FaultInject
{
    virtual unsigned long get_time_earliest_action(void) const { return 0; }
    virtual unsigned long get_time_latest_action(void) const { return 0; }
    virtual unsigned long jobs_applied(void) const { return 0; }

    virtual Plugin::ret_t init(void) override { return Plugin::RET::OK; }
    virtual Plugin::ret_t eval(uint64_t cycle, bool debug = false) { return Plugin::RET::OK; };
    virtual Plugin::ret_t final(uint64_t cycle) override { return Plugin::RET::OK; }

  public:
    FaultInjectISS(const std::string &name, fivp::FIVPCore const &fivpcore, ::pf::util::Config const &loadcfg,
                   std::filesystem::path output_path = "");
};

class FaultInjectRTL : public FaultInject, public sc_core::sc_module
{
    SC_HAS_PROCESS(FaultInjectRTL);

  public:
    virtual void injection_process(void) = 0;

    virtual unsigned long get_time_earliest_action(void) const = 0;
    virtual unsigned long get_time_latest_action(void) const = 0;
    virtual unsigned long jobs_applied(void) const = 0;

  protected:
    std::shared_ptr<vrtlfi::td::TD_API const> td_{ nullptr };

  public:
    FaultInjectRTL(std::string const &name, fivp::FIVPCore const &fivpcore, ::pf::util::Config const &loadcfg,
                   std::shared_ptr<vrtlfi::td::TD_API const> td, std::filesystem::path output_path = "");
};

class FaultInjectRTLAbsolute final : public FaultInjectRTL
{
  public:
    class Job
    {
      public:
        typedef enum ACTION
        {
            START = 1,
            STOP,
            WITHDRAW,
            NONE = 0
        } action_t;

        int nmb_injections_{ 0 };
        bool active_{ false };

        vrtlfi::td::TDentry *target_{ nullptr };

        vrtlfi::INJ_TYPE_t type_;
        std::vector<unsigned> bits_;
        std::list<std::pair<unsigned long, action_t>> schedule_; // {cycle, action}
      protected:
        int verify_injection(void);

      public:
        void foreach_scheduleentry(
            const std::function<bool(std::pair<unsigned long, action_t> const &entry)> &func) const
        {
            for (const auto &it : schedule_)
            {
                std::pair<unsigned long, action_t> x{ it.first, it.second };
                if (!func(x))
                    break;
            }
        }
        bool is_active(void) const { return active_; }
        int get_nmb_injections(void) { return nmb_injections_; }
        int parse_ini(const vrtlfi::td::TD_API &td, const std::string &name_str, const std::string &type_str,
                      const std::string &schedule_str, const std::string &field_str,
                      const std::string &field_value_str);
        action_t notify(uint64_t event);
        void prepare(void) const;
        std::string str(void);

        Job(void) {}
        virtual ~Job(void){};
    };

  protected:
    std::list<std::unique_ptr<Job>> joblist_{};
    int connect_API(std::shared_ptr<vrtlfi::td::TD_API const>, ::pf::util::Config const &loadcfg);

  public:
    void injection_process(void); // SC_THREAD

    unsigned long get_time_earliest_action(void) const override;
    unsigned long get_time_latest_action(void) const override;
    virtual unsigned long jobs_applied(void) const override { return joblist_.empty(); }

    Plugin::ret_t init(void) override { return Plugin::RET::OK; }
    Plugin::ret_t eval(unsigned long cycle, bool debug = false) override;
    Plugin::ret_t final(unsigned long cycle) override { return Plugin::RET::OK; }

    FaultInjectRTLAbsolute(std::string const &name, fivp::FIVPCore const &fivpcore, ::pf::util::Config const &loadcfg,
                           std::shared_ptr<vrtlfi::td::TD_API const> td, std::filesystem::path output_path = "");
};

class FaultInjectRTLRelative final : public FaultInjectRTL
{
  public:
    void injection_process(void); // SC_THREAD

    unsigned long get_time_earliest_action(void) const override;
    unsigned long get_time_latest_action(void) const override;
    virtual unsigned long jobs_applied(void) const override { return 0; }

    Plugin::ret_t init(void) override { return Plugin::RET::OK; }
    Plugin::ret_t eval(unsigned long cycle, bool debug = false) override;
    Plugin::ret_t final(unsigned long cycle) override { return Plugin::RET::OK; }

    FaultInjectRTLRelative(std::string const &name, fivp::FIVPCore const &fivpcore, ::pf::util::Config const &loadcfg,
                           std::shared_ptr<vrtlfi::td::TD_API const> td, std::filesystem::path output_path = "");
};

} // namespace plugin

std::string stringify(vrtlfi::INJ_TYPE_t x);
std::string stringify(plugin::FaultInjectRTLAbsolute::Job::action_t x);

} // namespace fivp

#endif /* __COMMON_PLUGIN_FAULTINJECT_SC_HPP__ */
