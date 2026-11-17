// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file config.cpp
/// @date 2021-05-27
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "util/config.hpp"

#include <cassert>
#include <iostream>

namespace pf
{
namespace util
{

Config Config::applyDefaults(const Config &cfg) const
{
    Config defaultCfg = *this;
    for (const auto &k2v : cfg.keyToValue_)
    {
        if (keyToValue_.count(k2v.first) == 0)
        {
            defaultCfg.set(k2v.first, k2v.second);
        }
    }
    return defaultCfg;
}

void Config::update_existing(const Config &cfg)
{
    for (const auto &k2v : cfg.keyToValue_)
    {
        if (keyToValue_.count(k2v.first) != 0)
        {
            set(k2v.first, k2v.second);
        }
    }
}

Config Config::getSubConfig(const std::string &key) const
{
    auto keyPrefix = key + ".";
    Config subCfg;
    for (const auto &k2v : keyToValue_)
    {
        if (!k2v.first.compare(0, keyPrefix.size(), keyPrefix))
        {
            subCfg.set(k2v.first.substr(keyPrefix.size()), k2v.second);
        }
    }
    subCfg.dbgTrace_ = dbgTrace_ + keyPrefix;
    return subCfg;
}

void Config::print() const
{
    for (const auto &k2v : keyToValue_)
    {
        std::cout << k2v.first << " = " << k2v.second << std::endl;
    }
}

} // namespace util
} // namespace pf
