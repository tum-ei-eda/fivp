// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file utility.cpp
/// @date 2022-06-13
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "util/utility.hpp"
#include "targetdictionary.hpp"

namespace fivp
{
namespace util
{

std::vector<std::string> split_inistring(const std::string &inistr, const std::string &delimiter)
{
    std::vector<std::string> ret;
    size_t last = 0;
    size_t next = 0;
    do
    {
        next = inistr.find(delimiter, last);
        ret.push_back(inistr.substr(last, next - last));
        last = next + 1;
    } while (next != std::string::npos);
    return (ret);
}

} // namespace util
} // namespace fivp

namespace vrtlfi
{

namespace util
{

std::vector<std::string> split_inistring(const std::string &inistr, const std::string &delimiter)
{
    return fivp::util::split_inistring(inistr, delimiter);
}

} // namespace util
} // namespace vrtlfi
