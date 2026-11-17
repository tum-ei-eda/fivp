// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file utility.hpp
/// @date 2022-06-13
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_UTIL_UTILITY_HPP__
#define __COMMON_UTIL_UTILITY_HPP__

#include <boost/program_options.hpp>
#include <boost/filesystem.hpp>
#include <stdint.h>
#include "util/macros.hpp"
#include "util/config.hpp"

#include <string>

////////////////////////////// NAMED TEMPLATES //////////////////////////
template <char... chars>
using tstring = std::integer_sequence<char, chars...>;

template <typename T, T... chars>
constexpr tstring<chars...> operator""_tstr()
{
    return {};
}

namespace fivp
{

namespace util
{

std::vector<std::string> split_inistring(const std::string &inistr, const std::string &delimiter);

template <typename... Strings>
std::string concat(Strings &&...strings)
{
    std::string result;
    result.reserve(pf::util::detail::concatenate_impl<Strings...>::size(std::forward<Strings>(strings)...));
    pf::util::detail::concatenate_impl<Strings...>::concatenate(result, std::forward<Strings>(strings)...);
    return result;
}

template <typename base_t>
struct IntervalList
{
    struct Interval
    {
        const base_t start_{};
        const base_t end_{};
        Interval(base_t const &start, base_t const &end)
            : start_(start <= end ? start : end)
            , end_(start <= end ? end : start)
        {
        }
        inline bool in_range(base_t const &val) const { return ((val >= start_ && val <= end_) ? true : false); }
        inline bool in_range(base_t const &val, size_t length) const
        {
            if (in_range(val))
            {
                return (((val + length - 1) <= end_) ? true : false);
            }
            return false;
        }
        inline bool in_range(Interval const &seg) const { return in_range(seg.start_, seg.end_ - seg.start_); }
        std::string to_string(void) const { return concat(std::to_string(start_), ":", std::to_string(end_)); }
    };
    typedef std::vector<Interval> segments_t;
    segments_t segs_{};

    IntervalList() = default;
    IntervalList(const char *x)
        : IntervalList()
    {
    }

    IntervalList(std::string const &str, std::string const &range_delimiter = ";",
                 std::string const &interval_delimiter = ":")
    {
        if (str != "")
        {
            auto ranges = split_inistring(str, range_delimiter);

            for (const auto &range : ranges)
            {
                auto interval = split_inistring(range, interval_delimiter);
                auto end = pf::util::lexical_cast<base_t>(interval[0]);
                auto start = pf::util::lexical_cast<base_t>(interval[1]);

                segs_.push_back({ start, end });
            }
        }
    }
};

} // namespace util

} // namespace fivp

namespace vrtlfi
{

namespace util
{
// LEGACY!
std::vector<std::string> split_inistring(const std::string &inistr, const std::string &delimiter);

} // namespace util

} // namespace vrtlfi

#endif /* __COMMON_UTIL_UTILITY_HPP__ */
