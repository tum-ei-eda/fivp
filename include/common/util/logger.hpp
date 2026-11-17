// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file logger.hpp
/// @date 2021-05-28
/// @brief configurable logger class
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __PROXYFABRIC_UTIL_LOGGER_HPP__
#define __PROXYFABRIC_UTIL_LOGGER_HPP__

#include "util/macros.hpp"

#include <boost/lambda/lambda.hpp>

#include <boost/log/sinks.hpp>
#include <boost/log/utility/setup/formatter_parser.hpp>
#include <boost/log/sources/logger.hpp>
#include <boost/log/trivial.hpp>
#include <boost/log/utility/setup/file.hpp>
#include <boost/log/utility/setup/common_attributes.hpp>
#include <boost/log/utility/setup/console.hpp>
#include <boost/log/expressions.hpp>
#include <boost/log/attributes/scoped_attribute.hpp>

#include <boost/lambda/lambda.hpp>

#include <iostream>

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for proxyfabric
namespace pf
{

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for utility stuff
namespace util
{

using namespace boost::log;

class LoggerBase
{
    std::string header_{};
    std::string footer_{};

  public:
    virtual void set_header(const std::string &x) { header_ = x; }
    virtual void set_footer(const std::string &x) { footer_ = x; }

    virtual void operator<<(const std::string &os) { log(os); }
    virtual void log(const std::string &os)
    {
        static bool first = true;
        if (__UNLIKELY(first))
        {
            first = false;
            std::cout << header_ << std::endl << os;
        }
        else
        {
            std::cout << os;
        }
    }
};

BOOST_LOG_ATTRIBUTE_KEYWORD(tag_attr, "Tag", std::string);

template <typename backend_t>
class Logger : public LoggerBase
{
    typedef sinks::synchronous_sink<backend_t> sink_t;
    const std::string format = "%Message%";
    const std::string tag_;

  protected:
    boost::shared_ptr<backend_t> backend_{};
    boost::shared_ptr<sink_t> sink_{};
    sources::logger lg_{};

  public:
    void operator<<(const std::string &os) { log(os); }
    void log(const std::string &os)
    {
        BOOST_LOG_SCOPED_THREAD_TAG("Tag", tag_);
        BOOST_LOG(lg_) << os;
    }

    virtual void set_header(const std::string &x) { sink_->locked_backend()->set_open_handler(boost::lambda::_1 << x); }
    virtual void set_footer(const std::string &x)
    {
        sink_->locked_backend()->set_close_handler(boost::lambda::_1 << x);
    }

    Logger(boost::shared_ptr<backend_t> backend, const std::string &file)
        : LoggerBase()
        , tag_(file)
        , backend_(backend)
    {
        sink_ = boost::make_shared<sink_t>(backend_);
        sink_->set_formatter(boost::log::parse_formatter(format));
        sink_->set_filter(tag_attr == tag_);
        core::get()->add_sink(sink_);
    }

    virtual ~Logger(void) { core::get()->remove_sink(sink_); }
};

class FileRotateLogger : public Logger<sinks::text_file_backend>
{
  public:
    FileRotateLogger(const std::string &fpathname, size_t rotation_size = 1024 * 1024)
        : Logger(boost::make_shared<sinks::text_file_backend>(
                     keywords::file_name = fpathname,
                     keywords::target_file_name =
                         fpathname.substr(0, fpathname.rfind(".")) + "_%3N" + fpathname.substr(fpathname.rfind(".")),
                     keywords::rotation_size = rotation_size, keywords::auto_flush = true),
                 fpathname)
    {
    }
    virtual ~FileRotateLogger(void) {}
};

} // namespace util

} // namespace pf

#endif // __PROXYFABRIC_UTIL_LOGGER_HPP__
