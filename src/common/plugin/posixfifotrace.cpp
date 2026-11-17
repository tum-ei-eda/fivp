// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file posixfifotrace.cpp
/// @date 2021-06-02
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "plugin/posixfifotrace.hpp"

#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <stdlib.h>
#include <errno.h>

#include <poll.h>

#include "proxyfabric.hpp"

namespace vrtlfi
{
namespace plugin
{

void PosixFifoTrace::posixfifoin_thread(void)
{
    auto can_read = [this](struct pollfd &fds)
    {
        if (fd_fifo_in_)
        {
            int res = poll(&fds, 1, -1);
            if (res < 0 || fds.revents & (POLLERR | POLLNVAL))
            {
                return (fds.revents & (POLLERR | POLLNVAL));
            }
            return (fds.revents & POLLIN);
        }
        return POLLERR;
    };

    try
    {
        std::istream in(fd_fifo_in_.get());
        struct pollfd fds
        {
            .fd = (*fd_fifo_in_)->handle(), .events = POLLIN
        };
        while (1)
        {
            auto res = can_read(fds);
            if (res & POLLIN)
            {
                char p;
                in.get(p);
                log(pf::util::concatenate(boost::lexical_cast<std::string>(pf_->get_time()), ",", p));
            }
            else if (tracing_terminated_ == true)
            {
                break;
            }
            else if (res & POLLERR | POLLNVAL)
            {
                std::cerr << "> PosixFifoTrace poll invalid or error. Exiting ..." << std::endl;
                break;
            }
            else
            {
                std::cerr << "> PosixFifoTrace unhandled event. Ignoring ..." << std::endl;
            }
        }
    }
    catch (boost::thread_interrupted &)
    {
        log("> PosixFifoTrace thread interrupted");
    }
    log("> PosixFifoTrace thread done.\n");
    thread_.reset();
}

pf::plugin::Plugin::ret_t PosixFifoTrace::init(void)
{
    namespace io = boost::iostreams;
    using src = boost::iostreams::file_descriptor_source;

    int fd_in;

    struct stat attribut;
    if ((mkfifo(fifo_path_.c_str(), S_IRUSR | S_IWUSR)) == -1)
    {
        if (errno != EEXIST)
        {
            exit(EXIT_FAILURE);
        }
    }

    if (stat(fifo_path_.c_str(), &attribut) == -1)
    {
        exit(EXIT_FAILURE);
    }

    fd_in = open(fifo_path_.c_str(), O_RDWR);
    if (fd_in < 0)
    {
        exit(EXIT_FAILURE);
    }

    fd_fifo_in_ = std::make_shared<io::stream_buffer<src>>(src(fd_in, io::file_descriptor_flags::close_handle));

    thread_ = std::make_shared<boost::thread>(boost::bind(&PosixFifoTrace::posixfifoin_thread, this));

    return Plugin::RET::OK;
}

pf::plugin::Plugin::ret_t PosixFifoTrace::eval(uint64_t cycle, bool debug)
{
    if (thread_ != nullptr)
    {
        return Plugin::RET::OK;
    }
    else
    {
        return Plugin::RET::EXCEPT;
    }
}

pf::plugin::Plugin::ret_t PosixFifoTrace::final(uint64_t cycle)
{
    if (thread_ != nullptr)
    {
        thread_->interrupt();
    }
    return Plugin::RET::OK;
}

PosixFifoTrace::PosixFifoTraceConfig::PosixFifoTraceConfig(void)
{
    set("fifo_path", "");
}

PosixFifoTrace::PosixFifoTrace(const std::string &name, pf::ProxyFabric const *pf, const pf::util::Config &loadcfg,
                               std::filesystem::path output_path)
    : Plugin(name, pf, loadcfg.getSubConfig(name), output_path)
{
    PosixFifoTraceConfig config;
    config.update_existing(loadcfg.getSubConfig(name_));

    pf::plugin::Plugin::logger_->set_header("sample[cycle],message\n");

    fifo_path_ = config.get<std::string>("fifo_path");
    config.get<std::string>("fifo_path");
}

PosixFifoTrace::~PosixFifoTrace(void)
{
    if (fd_fifo_in_->is_open())
    {
        fd_fifo_in_->close();
    }
    tracing_terminated_ = true;
}

} // namespace plugin
} // namespace vrtlfi
