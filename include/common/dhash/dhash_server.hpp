// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file dhash_server.hpp
/// @note code heavily influenced by boost::asio example for daytime server tutorials:
///       https://www.boost.org/doc/libs/1_78_0/doc/html/boost_asio/tutorial.html
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_DHASH_DHASH_SERVER_HPP__
#define __COMMON_DHASH_DHASH_SERVER_HPP__

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <set>
#include <string>
#include <boost/bind/bind.hpp>
#include <boost/shared_ptr.hpp>
#include <boost/enable_shared_from_this.hpp>
#include <boost/asio.hpp>
#include <boost/array.hpp>

#include "dhash/h5_dhash.hpp"
#include "dhash/dhash.hpp"

#include <boost/archive/binary_iarchive.hpp>
#include <boost/archive/binary_oarchive.hpp>
#include <boost/iostreams/device/array.hpp>
#include <boost/iostreams/stream.hpp>

#include <unordered_map>

using boost::asio::steady_timer;
using boost::asio::ip::tcp;

#include "util/logging.hpp"
using namespace fivp::util::logging;

namespace dhash
{
class TCP_Server
{
    class Session : public std::enable_shared_from_this<Session>
    {
        tcp::socket socket_;
        DhashCache &channel_;
        // steady_timer input_deadline_;
        // std::deque<Response> output_queue_;
        // steady_timer non_empty_output_queue_;
        // steady_timer output_deadline_;
        char input_buffer_[256];
        boost::asio::streambuf output_buf;
        bool stopped_{ false };

      public:
        Session(tcp::socket socket, DhashCache &channel);
        virtual ~Session(void);
        void start(void);
        void stop(void);

      private:
        void do_read(void);
        void handle_read(const boost::system::error_code &ec);
        void do_write(Response &&rsp);
        void handle_write(const boost::system::error_code &ec);
    };

    std::size_t tcp_port_;
    boost::asio::io_context &io_context_;
    tcp::acceptor acceptor_;

  public:
    DhashCache workload_;
    TCP_Server(boost::asio::io_context &io_context, std::string const &tcp_port);

    void save_workload(std::filesystem::path h5_out_file_path);
    void restore_workload(std::filesystem::path h5_out_file_path);

    void stop(void);

  private:
    void do_accept(void);
};

} // namespace dhash

#endif // __COMMON_DHASH_DHASH_SERVER_HPP__