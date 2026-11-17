// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "util/runtime_arguments.hpp"

#include <boost/program_options.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
namespace fs = std::filesystem;
namespace po = boost::program_options;
using fivp::util::parse_runtime_arguments;
using RuntimeArguments = po::variables_map;

void require(bool condition, const std::string &message)
{
    if (!condition)
        throw std::runtime_error(message);
}

class Fixtures
{
  public:
    Fixtures()
        : original_(fs::current_path())
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = fs::temp_directory_path() / ("fivp-runtime-arguments-" + std::to_string(stamp));
        require(fs::create_directory(path_), "Could not create isolated fixture directory");
        fs::current_path(path_);
    }

    ~Fixtures()
    {
        std::error_code ignored;
        fs::current_path(original_, ignored);
        fs::remove_all(path_, ignored);
    }

    static void write(const fs::path &path, const std::string &contents)
    {
        if (!path.parent_path().empty())
            fs::create_directories(path.parent_path());
        std::ofstream stream(path, std::ios::binary);
        stream << contents;
        require(static_cast<bool>(stream), "Could not write fixture " + path.string());
    }

  private:
    fs::path original_;
    fs::path path_;
};

class Suite
{
  public:
    Suite()
        : description_("Test runtime options")
    {
        description_.add_options()("help,h", "Show help")(
            "args-file", po::value<std::vector<std::string>>()->composing(),
            "Read arguments")("elfs", po::value<std::string>()->required(), "Required ELF input")(
            "count,n", po::value<int>()->default_value(7)->notifier([this](int) { ++notifications_; }),
            "Count")("path,p", po::value<std::string>()->default_value("default-path"), "Path")(
            "label,l", po::value<std::string>(), "Label")("literal", po::value<std::string>(), "Literal text")(
            "empty", po::value<std::string>(), "Empty text")("tail", po::value<std::string>(), "Trailing text")(
            "reference,r", po::value<bool>()->default_value(false)->implicit_value(true), "Reference run");
    }

    void test(const std::string &name, const std::function<void()> &body)
    {
        try
        {
            body();
            ++passed_;
        }
        catch (const std::exception &error)
        {
            throw std::runtime_error(name + ": " + error.what());
        }
    }

    RuntimeArguments parse(std::vector<std::string> arguments)
    {
        const auto before = notifications_;
        auto result = parse_runtime_arguments(arguments, description_);
        require(notifications_ == before, "Parser called a notifier before the caller requested notification");
        return result;
    }

    void rejects(const std::vector<std::string> &arguments, const std::string &diagnostic = {})
    {
        bool threw = false;
        try
        {
            parse(arguments);
        }
        catch (const std::exception &error)
        {
            threw = true;
            require(*error.what() != '\0', "Parser error should include a diagnostic");
            require(std::string(error.what()).find(diagnostic) != std::string::npos,
                    "Parser diagnostic should include " + diagnostic);
        }
        require(threw, "Expected invalid arguments to be rejected");
    }

    static std::string text(const RuntimeArguments &result, const std::string &key)
    {
        return result.at(key).as<std::string>();
    }

    static int count(const RuntimeArguments &result) { return result.at("count").as<int>(); }
    static bool reference(const RuntimeArguments &result) { return result.at("reference").as<bool>(); }

    int notifications() const { return notifications_; }
    int passed() const { return passed_; }

  private:
    po::options_description description_;
    int notifications_ = 0;
    int passed_ = 0;
};
} // namespace

int main()
{
    try
    {
        Fixtures fixtures;
        Suite suite;
        suite.test("defaults and deferred required validation",
                   [&]
                   {
                       auto result = suite.parse({});
                       require(Suite::count(result) == 7 && result.at("count").defaulted(), "Missing numeric default");
                       require(Suite::text(result, "path") == "default-path" && result.at("path").defaulted(),
                               "Missing string default");
                       require(!Suite::reference(result) && result.at("reference").defaulted(), "Missing bool default");
                       require(!result.count("elfs"), "Parser invented a required value");
                       bool required_error = false;
                       try
                       {
                           po::notify(result);
                       }
                       catch (const po::required_option &)
                       {
                           required_error = true;
                       }
                       require(required_error, "Caller notification must still enforce required options");
                   });
        suite.test("help does not notify",
                   [&]
                   {
                       auto result = suite.parse({ "--help" });
                       require(result.count("help") == 1, "Help missing");
                       require(!result.count("elfs"), "Help should not require an ELF during parsing");
                   });
        suite.test("required value from file and explicit caller notification",
                   [&]
                   {
                       Fixtures::write("required.args", "--elfs program.elf\n--count 13\n");
                       auto result = suite.parse({ "--args-file", "required.args" });
                       require(Suite::text(result, "elfs") == "program.elf" && Suite::count(result) == 13,
                               "File values were not stored");
                       require(!result.at("count").defaulted(), "File value marked as a default");
                       require(result.at("path").defaulted(), "An unspecified default was lost");
                       const auto before = suite.notifications();
                       po::notify(result);
                       require(suite.notifications() == before + 1, "Caller notifier did not run exactly once");
                   });
        suite.test("quoted tokens, escaped quotes and empty strings",
                   [&]
                   {
                       Fixtures::write("quoted.args", R"ARGS(--elfs 'program with spaces.elf'
--label="say \"hello\""
--empty ''
--tail pre"middle space"'post'
)ARGS");
                       auto result = suite.parse({ "--args-file=quoted.args" });
                       require(Suite::text(result, "elfs") == "program with spaces.elf", "Single quote handling");
                       require(Suite::text(result, "label") == "say \"hello\"", "Double quote escape handling");
                       require(Suite::text(result, "empty").empty(), "Empty quoted token disappeared");
                       require(Suite::text(result, "tail") == "premiddle spacepost", "Adjacent quoted fragments split");
                   });
        suite.test("escaped whitespace and backslash",
                   [&]
                   {
                       Fixtures::write("escape.args", "--elfs binary.elf --path some\\ path/file\\\\name\n");
                       auto result = suite.parse({ "--args-file", "escape.args" });
                       require(Suite::text(result, "path") == "some path/file\\name",
                               "Backslash escapes were not decoded");
                   });
        suite.test("comment boundaries preserve embedded and quoted hashes",
                   [&]
                   {
                       Fixtures::write("comments.args",
                                       "# header\n--elfs app.elf # trailing comment\n"
                                       "--label one#two --path '#quoted' --literal \\#escaped\n# --count 999\n");
                       auto result = suite.parse({ "--args-file", "comments.args" });
                       require(Suite::text(result, "label") == "one#two", "Embedded hash became a comment");
                       require(Suite::text(result, "path") == "#quoted", "Quoted hash became a comment");
                       require(Suite::text(result, "literal") == "#escaped", "Escaped hash became a comment");
                       require(Suite::count(result) == 7, "Comment was parsed as an option");
                   });
        suite.test("LF continuations inside and outside quotes",
                   [&]
                   {
                       Fixtures::write("continued.args", "--elfs app.elf --label first\\\nsecond "
                                                         "--path \"third\\\nfourth\"\n");
                       auto result = suite.parse({ "--args-file", "continued.args" });
                       require(Suite::text(result, "label") == "firstsecond",
                               "Unquoted continuation inserted whitespace");
                       require(Suite::text(result, "path") == "thirdfourth", "Quoted continuation inserted whitespace");
                   });
        suite.test(
            "CRLF whitespace and continuation",
            [&]
            {
                Fixtures::write("windows.args", "# Windows file\r\n--elfs app.elf\r\n--count 19\r\n"
                                                "--label first\\\r\nsecond\r\n");
                auto result = suite.parse({ "--args-file=windows.args" });
                require(Suite::count(result) == 19 && Suite::text(result, "elfs") == "app.elf", "CRLF tokenization");
                require(Suite::text(result, "label") == "firstsecond", "CRLF continuation left a carriage return");
            });
        suite.test("no environment command glob or tilde expansion",
                   [&]
                   {
                       const std::string literal = "$HOME ${USER} $(touch expanded) `touch expanded` * ~";
                       Fixtures::write("literal.args",
                                       "--elfs app.elf --literal '" + literal + "' --path \"$HOME/*.elf\"\n");
                       auto result = suite.parse({ "--args-file", "literal.args" });
                       require(Suite::text(result, "literal") == literal, "Single quoted text was expanded");
                       require(Suite::text(result, "path") == "$HOME/*.elf", "Double quoted text was expanded");
                       require(!fs::exists("expanded"), "Argument file executed a shell command");
                   });
        suite.test("relative values remain relative to process CWD",
                   [&]
                   {
                       Fixtures::write("configs/a file.args", "--elfs relative/program.elf --path ./data.bin\n");
                       auto result = suite.parse({ "--args-file", "configs/a file.args" });
                       require(Suite::text(result, "elfs") == "relative/program.elf",
                               "ELF path was rebased to file directory");
                       require(Suite::text(result, "path") == "./data.bin", "Path value was normalized or rebased");
                   });
        suite.test("option aliases and both value forms",
                   [&]
                   {
                       Fixtures::write("aliases.args", "--elfs=file.elf -n 21 -p file-path -r\n");
                       auto result = suite.parse({ "--args-file=aliases.args", "-n", "22", "--path=cli-path" });
                       require(Suite::text(result, "elfs") == "file.elf" && Suite::count(result) == 22,
                               "Alias did not name the same canonical option");
                       require(Suite::text(result, "path") == "cli-path" && Suite::reference(result),
                               "Value form handling");
                   });
        suite.test("negative numeric CLI values remain values",
                   [&]
                   {
                       auto result = suite.parse({ "--elfs", "app.elf", "--count", "-7" });
                       require(Suite::count(result) == -7, "Negative long option value was rejected or changed");
                       result = suite.parse({ "--elfs", "app.elf", "-n", "-8" });
                       require(Suite::count(result) == -8, "Negative alias value was rejected or changed");
                   });
        suite.test("negative numeric file values remain values",
                   [&]
                   {
                       Fixtures::write("negative.args", "--elfs app.elf -n -9\n");
                       auto result = suite.parse({ "--args-file", "negative.args" });
                       require(Suite::count(result) == -9, "Negative file value was rejected or changed");
                   });
        Fixtures::write("first.args", "--elfs first.elf --count 1 --path first-path --reference\n");
        Fixtures::write("second.args", "--elfs=second.elf --count=2 --reference=false\n");
        suite.test("later files override earlier files without replacing unspecified values",
                   [&]
                   {
                       auto result = suite.parse({ "--args-file", "first.args", "--args-file=second.args" });
                       require(Suite::text(result, "elfs") == "second.elf" && Suite::count(result) == 2,
                               "Later file did not win");
                       require(Suite::text(result, "path") == "first-path",
                               "Later defaults replaced an earlier explicit value");
                       require(!Suite::reference(result) && !result.at("reference").defaulted(), "Explicit false lost");
                   });
        suite.test("CLI wins before file selectors",
                   [&]
                   {
                       auto result = suite.parse({ "--count", "31", "--elfs=cli.elf", "--reference=false", "--path",
                                                   "cli-path", "--args-file", "first.args" });
                       require(Suite::count(result) == 31 && Suite::text(result, "elfs") == "cli.elf",
                               "Later file replaced CLI");
                       require(!Suite::reference(result) && Suite::text(result, "path") == "cli-path",
                               "CLI bool/path lost");
                   });
        suite.test("CLI wins after files and between files",
                   [&]
                   {
                       auto result = suite.parse({ "--args-file", "first.args", "--count=32", "--reference",
                                                   "--args-file", "second.args", "--elfs", "cli.elf" });
                       require(Suite::count(result) == 32 && Suite::reference(result),
                               "File order changed CLI priority");
                       require(Suite::text(result, "elfs") == "cli.elf", "Trailing CLI option lost");
                   });
        const std::vector<std::pair<std::string, std::vector<std::string>>> invalid_cli{
            { "unknown long CLI option", { "--unknown" } },
            { "unknown long CLI option with value", { "--unknown=value" } },
            { "unknown short CLI option", { "-z" } },
            { "raw Verilator CLI argument", { "+verilator+seed+1" } },
            { "raw ETISS CLI arguments", { "-i", "config.ini" } },
            { "raw ETISS joined CLI argument", { "-iconfig.ini" } },
            { "positional CLI argument", { "stray" } },
            { "positional filename CLI argument", { "program.elf" } },
            { "positional CLI argument after delimiter", { "--", "stray" } },
            { "registered CLI option after delimiter", { "--", "--reference" } },
            { "unknown CLI option after delimiter", { "--", "--unknown" } },
            { "abbreviated long CLI option", { "--ref" } },
            { "abbreviated long CLI option with value", { "--coun=1" } },
            { "abbreviated args-file selector", { "--args-fil=required.args" } },
            { "mixed known and unknown CLI options", { "--elfs", "app.elf", "--unknown", "--count", "4" } },
            { "unknown CLI option before help", { "--unknown", "--help" } },
            { "unknown CLI option after help", { "--help", "--unknown" } },
            { "unknown CLI option with valid file", { "--args-file", "required.args", "--unknown" } },
        };
        for (const auto &[name, arguments] : invalid_cli)
            suite.test(name, [&] { suite.rejects(arguments); });
        suite.test("invalid argument file diagnostic names the file",
                   [&]
                   {
                       Fixtures::write("configs/wrong options.args", "--elfs app.elf --unknown\n");
                       suite.rejects({ "--args-file", "configs/wrong options.args" }, "configs/wrong options.args");
                   });
        suite.test(
            "empty and comment-only files preserve defaults",
            [&]
            {
                Fixtures::write("empty.args", "");
                Fixtures::write("only-comments.args", " # ignored\r\n\t# also ignored\n");
                auto result =
                    suite.parse({ "--elfs", "cli.elf", "--args-file", "empty.args", "--args-file=only-comments.args" });
                require(Suite::count(result) == 7 && result.at("count").defaulted(), "Empty layer suppressed defaults");
            });

        const std::vector<std::pair<std::string, std::string>> invalid_files{
            { "unterminated single quote", "--elfs 'app.elf" },
            { "unterminated double quote", "--elfs \"app.elf" },
            { "trailing escape", "--elfs app.elf --label value\\" },
            { "escape at end of double quote", "--elfs app.elf --label \"value\\" },
            { "unknown file option", "--elfs app.elf --external=value" },
            { "unknown short file option", "--elfs app.elf -z" },
            { "raw Verilator file argument", "--elfs app.elf +verilator+seed+1" },
            { "raw ETISS file arguments", "--elfs app.elf -i config.ini" },
            { "abbreviated long file option", "--elfs app.elf --ref" },
            { "abbreviated long file option with value", "--elfs app.elf --coun=1" },
            { "positional file argument", "--elfs app.elf stray" },
            { "positional filename file argument", "program.elf" },
            { "positional argument after delimiter", "--elfs app.elf -- stray" },
            { "registered file option after delimiter", "--elfs app.elf -- --reference" },
            { "unknown file option with help", "--help --unknown" },
            { "missing file option value", "--elfs" },
            { "nested file separate value", "--args-file required.args" },
            { "nested file equals value", "--args-file=required.args" },
            { "duplicate scalar file option", "--elfs app.elf --count 1 --count 2" },
            { "duplicate scalar file alias", "--elfs app.elf --count 1 -n 2" },
            { "invalid numeric file value", "--elfs app.elf --count twelve" },
            { "invalid bool file value", "--elfs app.elf --reference=maybe" },
        };
        for (const auto &[name, contents] : invalid_files)
        {
            suite.test(name,
                       [&]
                       {
                           Fixtures::write("invalid.args", contents);
                           suite.rejects({ "--args-file", "invalid.args" });
                       });
        }
        suite.test("missing argument file", [&] { suite.rejects({ "--args-file", "does-not-exist.args" }); });
        suite.test("missing args-file path", [&] { suite.rejects({ "--args-file" }); });
        suite.test("empty args-file path", [&] { suite.rejects({ "--args-file=" }); });
        suite.test("duplicate CLI scalar option",
                   [&] { suite.rejects({ "--elfs", "app.elf", "--count", "1", "-n", "2" }); });
        suite.test("duplicate CLI scalar remains invalid with a file layer",
                   [&] { suite.rejects({ "--count", "1", "--args-file", "first.args", "--count=2" }); });
        suite.test("duplicate scalar file remains invalid when CLI overrides it",
                   [&]
                   {
                       Fixtures::write("duplicate.args", "--elfs app.elf --count 1 -n 2\n");
                       suite.rejects({ "--args-file", "duplicate.args", "--count", "3" });
                   });
        suite.test("duplicate earlier file remains invalid when a later file overrides it",
                   [&] { suite.rejects({ "--args-file", "duplicate.args", "--args-file", "second.args" }); });
        suite.test("invalid numeric file value remains invalid when CLI overrides it",
                   [&]
                   {
                       Fixtures::write("invalid-number.args", "--elfs app.elf --count not-an-integer\n");
                       suite.rejects({ "--args-file", "invalid-number.args", "--count", "3" });
                   });
        suite.test("invalid numeric earlier file remains invalid when a later file overrides it",
                   [&] { suite.rejects({ "--args-file", "invalid-number.args", "--args-file", "second.args" }); });
        suite.test("invalid numeric CLI value", [&] { suite.rejects({ "--elfs", "app.elf", "--count=bad" }); });
        std::cout << "Runtime argument tests passed: " << suite.passed() << '\n';
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << "Runtime argument test failed: " << error.what() << '\n';
        return 1;
    }
}
