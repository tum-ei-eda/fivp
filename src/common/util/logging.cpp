// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file logging.cpp
/// @date 2023-08-21
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "util/logging.hpp"
#include <iostream>

namespace fivp
{

namespace util
{

namespace logging
{

const char *toString(LEVEL level)
{
    switch (level)
    {
    case OBLIGAT:
        return "\033[0;36m";
    case VERBOSE:
        return "\033[0;37m>";
    case INFO:
        return "\033[1;37mInfo ";
    case WARNING:
        return "\033[1;33mWarning ";
    case ERROR:
        return "\033[0;31mError ";
    default:
        return "Unknown";
    }
}

void toggle_silent(void)
{
    log(VERBOSE, "", true);
}
void toggle_verbose(void)
{
    log(VERBOSE, "", false, true);
}

void log(LEVEL level, const std::string &msg, bool silent_toggle, bool verbose_toggle)
{
    static bool silent = false;
    static bool verbose = false;
    std::stringstream x;
    if (silent_toggle)
    {
        silent = !silent;
    }
    if (verbose_toggle)
    {
        verbose = !verbose;
    }
    if (level == VERBOSE && !verbose)
    {
        return;
    }

    if ((silent == false) || ((silent == true) && (level == ERROR or level == OBLIGAT)))
    {
        switch (level)
        {
        case ERROR:
            std::cerr << util::concat(toString(level), msg, " \033[0m") << std::endl;
            break;
        case WARNING:
            std::cout << util::concat(toString(level), msg, " \033[0m") << std::endl;
            break;
        default:
            std::cout << util::concat(toString(level), " \033[0m", msg) << std::endl;
            break;
        }
    }
}

} // namespace logging
} // namespace util
} // namespace fivp
