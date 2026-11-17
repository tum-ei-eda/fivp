// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file plugin.cpp
/// @date 2021-05-31
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "plugin/plugin.hpp"

namespace pf
{
namespace plugin
{

Plugin::PluginConfig::PluginConfig(void)
{
    set("logger", "");                      // {<invalid>, stdout, filename}
    set("logger.rotate_size", 1024 * 1024); // 1MB
}

int Plugin::PluginConfig::apply_output_path(std::filesystem::path path)
{
    std::string logger = get<std::string>("logger");
    if (logger != "stdout" && logger != "")
    {
        path = path / logger;
        set("logger", path.string());
    }
    return 0;
}

Plugin::Plugin(const std::string &name, pf::ProxyFabric const *pf, const util::Config &loadcfg,
               std::filesystem::path output_path)
    : name_(name)
    , pf_(pf)
{
    PluginConfig config;
    config.update_existing(loadcfg);
    config.apply_output_path(output_path);

    auto logger = config.get<std::string>("logger");
    if (logger != "")
    { // no logging
        if (logger == "stdout")
        {
            Plugin::set_logger();
        }
        else
        {
            auto x = config.get<unsigned int>("logger.rotate_size");
            Plugin::set_logger(std::make_shared<util::FileRotateLogger>(logger, x));
        }
    }
}

} // namespace plugin
} // namespace pf
