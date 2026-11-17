// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#pragma once

#include <boost/program_options.hpp>
#include <string>
#include <vector>

namespace fivp
{
namespace util
{

// The description must register args-file as a composing vector<string> option.
// Explicit CLI values override later files, earlier files, then defaults. Syntax
// and value types are validated per source; notify() is left to the caller
// (e.g. after --help). Runtime constraints apply to the merged configuration.
// All sources accept only registered options, with no positional arguments or
// abbreviated option names. Files cannot include other argument files.
boost::program_options::variables_map parse_runtime_arguments(
    const std::vector<std::string> &args, const boost::program_options::options_description &description);

} // namespace util
} // namespace fivp
