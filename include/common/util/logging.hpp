// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file logging.hpp
/// @date 2023-08-21
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __FIVP_COMMON_UTIL_LOGGING_HPP__
#define __FIVP_COMMON_UTIL_LOGGING_HPP__

// #include "util/macros.hpp"
#include "util/utility.hpp"

namespace fivp
{
namespace util
{
namespace logging
{

enum LEVEL
{
    OBLIGAT,
    VERBOSE,
    INFO,
    WARNING,
    ERROR
};

const char *toString(LEVEL level);
////////////////////////////////////////////////////////////////////////////////
/// \brief Toggle silent output (false on reset)
void toggle_silent(void);
////////////////////////////////////////////////////////////////////////////////
/// \brief Toggle verbose output (false on reset)
void toggle_verbose(void);
////////////////////////////////////////////////////////////////////////////////
/// \brief Log helper function
void log(LEVEL level, const std::string &msg, bool silent_toggle = false, bool verbose_toggle = false);

template <util::logging::LEVEL level, typename... Strings>
void LOG(Strings &&...strings)
{
    util::logging::log(level, util::concat(std::forward<Strings>(strings)...));
}

template <typename... Strings>
void LOG_VERBOSE(Strings &&...strings)
{
    util::logging::LOG<util::logging::VERBOSE>(std::forward<Strings>(strings)...);
}
template <typename... Strings>
void LOG_INFO(Strings &&...strings)
{
    util::logging::LOG<util::logging::INFO>(std::forward<Strings>(strings)...);
}
template <typename... Strings>
void LOG_ERROR(Strings &&...strings)
{
    util::logging::LOG<util::logging::ERROR>(std::forward<Strings>(strings)...);
}
template <typename... Strings>
void LOG_OBLIGAT(Strings &&...strings)
{
    util::logging::LOG<util::logging::OBLIGAT>(std::forward<Strings>(strings)...);
}
template <typename... Strings>
void LOG_WARNING(Strings &&...strings)
{
    util::logging::LOG<util::logging::WARNING>(std::forward<Strings>(strings)...);
}
template <typename... Strings>
void LOG_FATAL(Strings &&...strings)
{
    util::logging::LOG<util::logging::ERROR>(std::forward<Strings>(strings)...);
    throw std::runtime_error(std::string("Failed: ") + util::concat(std::forward<Strings>(strings)...));
}

template <typename... Strings>
void LOG_DEBUG(Strings &&...strings)
{
#if defined(DEBUG)
    LOG_OBLIGAT(std::forward<Strings>(strings)...);
#endif
}

} // namespace logging
} // namespace util
} // namespace fivp

#endif // __FIVP_COMMON_UTIL_LOGGING_HPP__
