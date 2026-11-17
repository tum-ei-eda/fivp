// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file faultinject.hpp
/// @date 2021-05-21
/// @brief fault injection plugin (extends simple on-cycle functionality of target dictionary
/// injector)
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __VRTLFI_PLUGIN_FAULTINJECT_HPP__
#define __VRTLFI_PLUGIN_FAULTINJECT_HPP__

#include "util/utility.hpp"
#include "plugin/plugin.hpp"
#include "util/config.hpp"

#include <memory>

#include "targetdictionary.hpp"

// forwards
namespace pf
{
class ProxyFabric;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for all vrtl-fi
namespace vrtlfi
{
////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for proxy fabric plugins
namespace plugin
{

class FaultInject final : public ::pf::plugin::Plugin
{

    class FaultInjectConfig final : public ::pf::plugin::Plugin::PluginConfig
    {
      public:
        FaultInjectConfig(void);
    };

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

      protected:
        int nmb_injections_{ 0 };
        bool active_{ false };

        vrtlfi::td::TDentry *target_{ nullptr };

        vrtlfi::INJ_TYPE_t type_;
        std::vector<unsigned> bits_;
        std::map<uint64_t, action_t> schedule_; // {cycle, action}
      protected:
        int verify_injection(void);

      public:
        bool is_active(void) const { return active_; }
        int get_nmb_injections(void) { return (nmb_injections_); }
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
    const vrtlfi::td::TD_API &td_;
    std::vector<std::unique_ptr<Job>> joblist_{};

  public:
    Plugin::ret_t init(void);
    Plugin::ret_t eval(uint64_t cycle, bool debug = false);
    Plugin::ret_t final(uint64_t cycle);

    FaultInject(const std::string &name, pf::ProxyFabric const *pf, const ::pf::util::Config &loadcfg,
                const td::TD_API &td, std::filesystem::path output_path = "");
};

} // namespace plugin

std::string stringify(INJ_TYPE_t x);
std::string stringify(plugin::FaultInject::Job::action_t x);

} // namespace vrtlfi

#endif /* __VRTLFI_PLUGIN_FAULTINJECT_HPP__ */
