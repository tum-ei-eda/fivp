// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file dhash_server.cpp
/// @note code heavily influenced by boost::asio example for daytime server tutorials:
///       https://www.boost.org/doc/libs/1_78_0/doc/html/boost_asio/tutorial.html
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include "dhash/dhash_server.hpp"
#include "util/h5_helper.hpp"
#include "H5Cpp.h"

#include <iostream>
#include <string>
#include <cstdlib>
#include <chrono>

#include <csignal>
#include <memory>

#include "util/logging.hpp"
using namespace fivp::util::logging;

std::unique_ptr<dhash::TCP_Server> server_p;
std::filesystem::path p;
bool do_h5_storage;

namespace
{
void shutdown_server(boost::asio::io_context &io_context, int signum)
{
    std::cout << "Interrupt signal (" << signum << ") received.\n";

    server_p->stop();

    if (do_h5_storage)
    {
        {                                                     // delete old file
            auto file = H5::H5File(p.c_str(), H5F_ACC_TRUNC); // gets closed on destruction
        }
        LOG_INFO("STORE DashCache to H5 file[", p.c_str(), "].");
        server_p->save_workload(p);
    }

    io_context.stop();
}
} // namespace

std::string get_help(void)
{
    return "Usage:\n\tdhash_serv tcp_port [h5_filepath]";
}

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        LOG_ERROR("Not enough arguments!");
        LOG_OBLIGAT(get_help());
        return 1;
    }
    else if (std::string(argv[1]) == "-h" || std::string(argv[1]) == "--help")
    {
        LOG_OBLIGAT(get_help());
        return 0;
    }

    do_h5_storage = (argc >= 3);

    std::string tcp_port = argv[1];

    boost::asio::io_context io_context;
    server_p = std::make_unique<dhash::TCP_Server>(io_context, tcp_port);

    LOG_INFO(": launch as server.");
    if (do_h5_storage) // check if H5 storage file exists, create if not
    {
        p = std::filesystem::path{ (const char *)(argv[2]) };
        if (!std::filesystem::exists(p))
        {
            // LOG_INFO("H5 file[", p.c_str(), "] does not exist. Creating it.");
            // auto file = H5::H5File(p.c_str(), H5F_ACC_TRUNC); // gets closed on destruction
        }
        else
        {
            LOG_INFO("RESTORE DashCache to H5 file[", p.c_str(), "].");
            server_p->restore_workload(p);
            // exists so we can initialize the DhashCache from H5
        }
    }

    boost::asio::signal_set signals(io_context, SIGINT, SIGTERM);
    signals.async_wait(
        [&io_context](const boost::system::error_code &ec, int signum)
        {
            if (!ec)
            {
                shutdown_server(io_context, signum);
            }
        });

    // launch server node
    try
    {
        io_context.run();
    }
    catch (std::exception &e)
    {
        LOG_ERROR(e.what());
        return 3;
    }

    return 0;
}
