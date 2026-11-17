// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "util/runtime_arguments.hpp"
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace fivp
{
namespace util
{
namespace
{

std::vector<std::string> read_arguments(const std::string &path)
{
    std::ifstream file(path);
    if (!file)
        throw std::runtime_error("cannot open argument file");
    const std::string contents{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
    if (file.bad())
        throw std::runtime_error("cannot read argument file");

    std::vector<std::string> result;
    std::string token;
    bool started = false;
    char quote = 0;
    size_t line = 1;
    size_t quote_line = 0;
    const auto finish = [&]()
    {
        if (started)
            result.push_back(token);
        token.clear();
        started = false;
    };
    for (size_t i = 0; i < contents.size(); ++i)
    {
        const char c = contents[i];
        if (c == '\0')
            throw std::runtime_error("NUL byte at line " + std::to_string(line));
        if (c == '\\' && quote != '\'')
        {
            if (++i == contents.size())
                throw std::runtime_error("unfinished escape at line " + std::to_string(line));
            if (contents[i] == '\r' && i + 1 < contents.size() && contents[i + 1] == '\n')
                ++i;
            if (contents[i] == '\n')
                ++line;
            else
            {
                if (contents[i] == '\0')
                    throw std::runtime_error("NUL byte at line " + std::to_string(line));
                token += contents[i];
                started = true;
            }
        }
        else if (quote)
        {
            if (c == quote)
                quote = 0;
            else
                token += c;
            if (c == '\n')
                ++line;
        }
        else if (c == '\'' || c == '"')
        {
            quote = c;
            quote_line = line;
            started = true;
        }
        else if (c == '#' && !started)
        {
            while (i + 1 < contents.size() && contents[i + 1] != '\n')
                ++i;
        }
        else if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
        {
            finish();
            if (c == '\n')
                ++line;
        }
        else
        {
            token += c;
            started = true;
        }
    }
    if (quote)
        throw std::runtime_error("unterminated quote starting at line " + std::to_string(quote_line));
    finish();
    return result;
}

boost::program_options::parsed_options parse_options(const std::vector<std::string> &args,
                                                     const boost::program_options::options_description &description)
{
    namespace po = boost::program_options;
    auto parsed = po::command_line_parser(args)
                      .options(description)
                      .style(po::command_line_style::default_style & ~po::command_line_style::allow_guessing)
                      .run();
    for (const auto &option : parsed.options)
    {
        if (option.string_key.empty())
            throw std::runtime_error("unexpected positional argument: " + option.value.front());
    }
    return parsed;
}

} // namespace

boost::program_options::variables_map parse_runtime_arguments(
    const std::vector<std::string> &args, const boost::program_options::options_description &description)
{
    namespace po = boost::program_options;
    po::variables_map result;
    po::store(parse_options(args, description), result);

    std::vector<po::parsed_options> files;
    const auto file_option = result.find("args-file");
    if (file_option != result.end())
    {
        for (const auto &path : file_option->second.as<std::vector<std::string>>())
        {
            try
            {
                auto parsed = parse_options(read_arguments(path), description);
                for (const auto &option : parsed.options)
                {
                    if (option.string_key == "args-file")
                        throw std::runtime_error(
                            "nested --args-file is not supported; pass each file on the command line");
                }
                // Validate even overridden value types and duplicate scalar options,
                // without checking required options or modifying bound variables.
                po::variables_map validation;
                po::store(parsed, validation);
                files.push_back(std::move(parsed));
            }
            catch (const std::exception &error)
            {
                throw std::runtime_error("argument file '" + path + "': " + error.what());
            }
        }
    }

    // Boost retains the first explicit scalar value but replaces defaults.
    // Store CLI first, then files in reverse order; concatenation would instead
    // reject a normal override as multiple occurrences of a scalar option.
    for (auto it = files.rbegin(); it != files.rend(); ++it)
        po::store(*it, result);
    return result;
}

} // namespace util
} // namespace fivp
