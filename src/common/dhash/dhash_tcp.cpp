// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file dhash_tcp.cpp
/// @note code heavily influenced by boost::asio example for daytime server tutorials:
///       https://www.boost.org/doc/libs/1_78_0/doc/html/boost_asio/tutorial.html
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include "dhash/dhash_server.hpp"
#include "util/h5_helper.hpp"

#include <iostream>
#include <string>
#include <cstdlib>
#include <chrono>

#include <csignal>
#include <memory>

#include "util/logging.hpp"
using namespace fivp::util::logging;

namespace dhash
{

TCP_Server::Session::~Session(void)
{
    LOG_DEBUG("close TCP_Session");
}

TCP_Server::Session::Session(tcp::socket socket, DhashCache &channel)
    : socket_(std::move(socket))
    , channel_{ channel }
{
}

void TCP_Server::Session::start(void)
{
    do_read();
}
void TCP_Server::Session::stop(void)
{
    boost::system::error_code ignored_ec;
    socket_.close(ignored_ec);
    stopped_ = true;
}

void TCP_Server::Session::do_read(void)
{
    // trace("Server reads.");
    boost::asio::async_read(socket_, boost::asio::buffer(input_buffer_),
                            boost::asio::transfer_at_least(sizeof(Request)),
                            boost::bind(&Session::handle_read, shared_from_this(), boost::placeholders::_1));
}

void TCP_Server::Session::handle_read(const boost::system::error_code &ec)
{
    LOG_DEBUG("[TCP_Session] enter handle_read()");

    if (stopped_)
        return;

    if (!ec)
    {
        // 1) decipher request
        Request req;
        {
            boost::iostreams::array_source source(input_buffer_);
            boost::iostreams::stream<boost::iostreams::array_source> stream(source);
            boost::archive::binary_iarchive in_archive(stream);
            in_archive >> req;
        }

        // 2) handle request
        Response rsp{ channel_.handle_request(req) };
        // output_queue_.push_back(rsp);
        // non_empty_output_queue_.expires_at(steady_timer::time_point::min());

        // 3) respond
        do_write(std::move(rsp));

        // 4) start next request
        // do_read();
    }
    else
    {
        stop();
    }
}

void TCP_Server::Session::do_write(Response &&rsp)
{
    // Start an asynchronous operation to send a message.
    // Response rsp{ output_queue_.front() };
    {
        std::ostream os(&output_buf);
        boost::archive::binary_oarchive out_archive(os);
        out_archive << rsp;
    }

    boost::asio::async_write(socket_, output_buf,
                             boost::bind(&Session::handle_write, shared_from_this(), boost::placeholders::_1));
}

void TCP_Server::Session::handle_write(const boost::system::error_code &ec)
{
    LOG_DEBUG("[TCP_Session] enter handle_write()");
    if (stopped_)
        return;

    if (!ec)
    {
        do_read();
    }
    else
    {
        stop();
    }
}

TCP_Server::TCP_Server(boost::asio::io_context &io_context, std::string const &tcp_port)
    : tcp_port_{ static_cast<size_t>(std::stoi(tcp_port.c_str())) }
    , io_context_{ io_context }
    , acceptor_(io_context, tcp::endpoint(tcp::v4(), tcp_port_))
{
    do_accept();
}

void TCP_Server::save_workload(std::filesystem::path h5_out_file_path)
{
    H5_DhashCache helper{ h5_out_file_path };
    helper.flush(workload_);
}
void TCP_Server::restore_workload(std::filesystem::path h5_out_file_path)
{
    H5_DhashCache helper{ h5_out_file_path };
    helper.restore(workload_);
}

void TCP_Server::stop(void)
{
    post(acceptor_.get_executor(),
         [this]
         {
             acceptor_.cancel(); /* or close() */
         });
}

void TCP_Server::do_accept(void)
{
    acceptor_.async_accept(make_strand(acceptor_.get_executor()),
                           [this](boost::system::error_code ec, tcp::socket socket)
                           {
                               if (!ec)
                               {
#if defined(DEBUG)
                                   std::stringstream ss;
                                   ss << socket.remote_endpoint();
                                   LOG_DEBUG("[TCP_Server] Accepted", ss.str());
#endif
                                   std::make_shared<Session>(std::move(socket), workload_)->start();

                                   do_accept();
                               }
                               else
                               {
                                   LOG_DEBUG("[TCP_Server] Accept:", ec.message());
                               }
                           });
}

} // namespace dhash