// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file plugin.hpp
/// @date 2021-05-11
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __PROXYFABRIC_PLUGIN_PLUGIN_HPP__
#define __PROXYFABRIC_PLUGIN_PLUGIN_HPP__

#include "util/config.hpp"
#include "util/logger.hpp"
#include "util/macros.hpp"

#include <stdint.h>
#include <memory>
#include <filesystem>

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for proxy fabric
namespace pf
{

// forwards
class ProxyFabric;

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for proxy fabric plugins
namespace plugin
{

class Plugin
{
    int id_{ -1 };

  protected:
    uint64_t raw_data_state_;

    std::shared_ptr<util::LoggerBase> logger_{ nullptr };
    const std::string name_;
    ProxyFabric const *pf_;

  public:
    typedef enum RET
    {
        EXCEPT = -1,
        OK = 0,
        SELF_REMOVE = 1,
    } ret_t;

    class PluginConfig : public util::Config
    {
      public:
        PluginConfig(void);
        virtual int apply_output_path(std::filesystem::path);
    };

    void log(const std::string &x)
    {
        if (logger_ != nullptr)
            *logger_ << x;
    }

    int get_id(void) const { return id_; }
    void set_id(int id) { id_ = id; }

    std::string get_name(void) const { return name_; }

    template <typename state_t>
    state_t get_state(void) const
    {
        return state_t::_from_integral(raw_data_state_);
    }

    virtual ret_t init(void) { return RET::OK; }

    virtual ret_t eval(uint64_t cycle, bool debug = false) { return RET::OK; }

    virtual ret_t final(uint64_t cycle) { return RET::OK; }

    Plugin(const std::string &name)
        : name_(name)
    {
    }

    Plugin(const std::string &name, pf::ProxyFabric const *pf, const util::Config &loadcfg,
           std::filesystem::path output_path = "");

    void set_logger(std::shared_ptr<util::LoggerBase> log = nullptr)
    {
        logger_ = (log != nullptr) ? log : std::make_shared<util::LoggerBase>();
    }

    virtual ~Plugin(void) {}
};

} // namespace plugin
} // namespace pf

#endif /* __PROXYFABRIC_PLUGIN_PLUGIN_HPP__ */
