// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file dhash_client.hpp
/// @note based on:
/// https://www.boost.org/doc/libs/1_78_0/doc/html/boost_asio/example/cpp03/timeouts/async_tcp_client.cpp
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_DHASH_DHASH_CLIENT_HPP__
#define __COMMON_DHASH_DHASH_CLIENT_HPP__

#include <boost/asio/buffer.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/read_until.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/write.hpp>
#include <boost/bind/bind.hpp>
#include <iostream>
#include <string>

#include "dhash/dhash.hpp"
#include <boost/archive/binary_iarchive.hpp>
#include <boost/archive/binary_oarchive.hpp>
#include <boost/iostreams/device/array.hpp>
#include <boost/iostreams/stream.hpp>

using boost::asio::steady_timer;
using boost::asio::ip::tcp;

#include "util/logging.hpp"
using namespace fivp::util::logging;

namespace dhash
{

class TCP_Client
{
  protected:
    std::size_t msg_cntr_{ 0 };

    std::string const tcp_port_;
    std::string const tcp_host_;
    boost::asio::io_context &io_context_;
    tcp::resolver resolver_;
    bool stopped_;
    tcp::resolver::results_type endpoints_;
    tcp::socket socket_;
    char input_buffer_[256];
    boost::asio::streambuf output_buf;
    steady_timer deadline_;

  public:
    TCP_Client(boost::asio::io_context &io_context, std::string const &tcp_host, std::string const &tcp_port)
        : tcp_port_{ tcp_port }
        , tcp_host_{ tcp_host }
        , io_context_{ io_context }
        , resolver_{ io_context }
        , stopped_{ false }
        , socket_{ io_context }
        , deadline_{ io_context }
    {
    }
    virtual ~TCP_Client(void) {}

    // Called by the user of the client class to initiate the connection process.
    // The endpoints will have been obtained using a tcp::resolver.
    void start(void)
    {

        tcp::resolver::results_type endpoints =
            (tcp_host_ != "") ? resolver_.resolve(tcp_host_, tcp_port_) : resolver_.resolve(tcp_port_);

        // Start the connect actor.
        endpoints_ = endpoints;
        // start_connect(endpoints_.begin());
        socket_.connect(*(endpoints.begin())); // synchronous

        // Start the deadline actor. You will note that we're not setting any
        // particular deadline here. Instead, the connect and input actors will
        // update the deadline prior to each asynchronous operation.
        // deadline_.async_wait(boost::bind(&TCP_Client::check_deadline, this));
    }
    // This function terminates all the actors to shut down the connection. It
    // may be called by the user of the client class, or by the class itself in
    // response to graceful termination or an unrecoverable error.
    virtual void stop(void)
    {
        stopped_ = true;
        boost::system::error_code ignored_ec;
        socket_.close(ignored_ec);
        deadline_.cancel();
    }

    Response try_mro_blocking(Request &req)
    {
        req.id_ = msg_cntr_++;
        std::ostream os(&output_buf);
        boost::archive::binary_oarchive out_archive(os);
        out_archive << req;

        // Start an synchronous operation to send a heartbeat message.
        LOG_DEBUG("request: ", req._to_string());
        boost::asio::write(socket_, output_buf);
        LOG_DEBUG("... sent.");

        // Start an synchronous operation to read a newline-delimited message.
        boost::asio::read(socket_, boost::asio::buffer(input_buffer_),
                          boost::asio::transfer_at_least(sizeof(Response)));

        Response rsp;
        {
            boost::iostreams::array_source source(input_buffer_);
            boost::iostreams::stream<boost::iostreams::array_source> stream(source);
            boost::archive::binary_iarchive in_archive(stream);
            in_archive >> rsp;
        }
        LOG_DEBUG("response: ", rsp._to_string());

        if (req.id_ != rsp.req_id_)
        {
            rsp.type_ = Response::type_t::MISMATCHING_ID;
        }

        return rsp;
    };

  protected:
    virtual void start_async_services(void) {};

  private:
    void check_deadline(void)
    {
        if (stopped_)
            return;

        // Check whether the deadline has passed. We compare the deadline against
        // the current time since a new asynchronous operation may have moved the
        // deadline before this actor had a chance to run.
        if (deadline_.expiry() <= steady_timer::clock_type::now())
        {
            // The deadline has passed. The socket is closed so that any outstanding
            // asynchronous operations are cancelled.
            socket_.close();

            // There is no longer an active deadline. The expiry is set to the
            // maximum time point so that the actor takes no action until a new
            // deadline is set.
            deadline_.expires_at(steady_timer::time_point::max());
        }

        // Put the actor back to sleep.
        deadline_.async_wait(boost::bind(&TCP_Client::check_deadline, this));
    }

    void start_connect(tcp::resolver::results_type::iterator endpoint_iter)
    {
        if (endpoint_iter != endpoints_.end())
        {
            std::stringstream ss;
            ss << "Trying " << endpoint_iter->endpoint() << "...";
            LOG_INFO("[TCP_Client] ", ss.str());

            // Set a deadline for the connect operation.
            deadline_.expires_after(boost::asio::chrono::milliseconds(600));

            // Start the asynchronous connect operation.
            socket_.async_connect(endpoint_iter->endpoint(), boost::bind(&TCP_Client::handle_connect, this,
                                                                         boost::placeholders::_1, endpoint_iter));
        }
        else
        {
            // There are no more endpoints to try. Shut down the client.
            stop();
        }
    }

    void handle_connect(const boost::system::error_code &ec, tcp::resolver::results_type::iterator endpoint_iter)
    {
        if (stopped_)
            return;

        // The async_connect() function automatically opens the socket at the start
        // of the asynchronous operation. If the socket is closed at this time then
        // the timeout handler must have run first.
        if (!socket_.is_open())
        {
            LOG_WARNING("[TCP_Client] Connect timed out.");

            // Try the next available endpoint.
            start_connect(++endpoint_iter);
        }
        else if (ec) // Check if the connect operation failed before the deadline expired.
        {
            LOG_ERROR("[TCP_Client] Connect error: ", ec.message());

            // We need to close the socket used in the previous connection attempt
            // before starting a new one.
            socket_.close();

            // Try the next available endpoint.
            start_connect(++endpoint_iter);
        }
        else // Otherwise we have successfully established a connection.
        {
            std::stringstream ss;
            ss << "Connected to " << endpoint_iter->endpoint();
            LOG_INFO("[TCP_Client] ", ss.str());

            start_async_services();
        }
    }
};

class TCP_AsyncHeartbeatClient : public TCP_Client
{
  protected:
    steady_timer heartbeat_timer_;

  public:
    TCP_AsyncHeartbeatClient(boost::asio::io_context &io_context, std::string const &tcp_host,
                             std::string const &tcp_port)
        : TCP_Client(io_context, tcp_host, tcp_port)
        , heartbeat_timer_(io_context)
    {
    }

    void stop(void) override
    {
        TCP_Client::stop();
        heartbeat_timer_.cancel();
    }

  protected:
    void start_async_services(void) override
    {
        // Start the input actor.
        start_read();
        // Start the heartbeat actor.
        start_write();
    }

  private:
    void start_read()
    {
        // Set a deadline for the read operation.
        deadline_.expires_after(boost::asio::chrono::seconds(30));

        // Start an asynchronous operation to read a newline-delimited message.
        boost::asio::async_read(socket_, boost::asio::buffer(input_buffer_),
                                boost::asio::transfer_at_least(sizeof(Response)),
                                boost::bind(&TCP_AsyncHeartbeatClient::handle_read, this, boost::placeholders::_1,
                                            boost::placeholders::_2));
    }

    void handle_read(const boost::system::error_code &ec, std::size_t n)
    {
        if (stopped_)
            return;

        if (!ec)
        {
            Response rsp;
            {
                boost::iostreams::array_source source(input_buffer_);
                boost::iostreams::stream<boost::iostreams::array_source> stream(source);
                boost::archive::binary_iarchive in_archive(stream);
                in_archive >> rsp;
            }
            LOG_DEBUG("[TCP_AsyncHeartbeatClient] response: ", rsp._to_string());

            start_read();
        }
        else
        {
            LOG_ERROR("[TCP_AsyncHeartbeatClient] Error on receive: ", ec.message());

            stop();
        }
    }

    void start_write()
    {
        static size_t id = 0;

        if (stopped_)
            return;

        Request req;
        req.type_ = Request::type_t::NONE;
        req.id_ = TCP_Client::msg_cntr_++;
        {
            std::ostream os(&output_buf);
            boost::archive::binary_oarchive out_archive(os);
            out_archive << req;
        }

        // Start an asynchronous operation to send a heartbeat message.
        boost::asio::async_write(socket_, output_buf,
                                 boost::bind(&TCP_AsyncHeartbeatClient::handle_write, this, boost::placeholders::_1));
    }

    void handle_write(const boost::system::error_code &ec)
    {
        if (stopped_)
            return;

        if (!ec)
        {
            // Wait 10 seconds before sending the next heartbeat.
            heartbeat_timer_.expires_after(boost::asio::chrono::seconds(10));
            heartbeat_timer_.async_wait(boost::bind(&TCP_AsyncHeartbeatClient::start_write, this));
        }
        else
        {
            LOG_ERROR("[TCP_AsyncHeartbeatClient] Error on heartbeat: ", ec.message());

            stop();
        }
    }
};

} // namespace dhash

//
// This class manages socket timeouts by applying the concept of a deadline.
// Some asynchronous operations are given deadlines by which they must complete.
// Deadlines are enforced by an "actor" that persists for the lifetime of the
// TCP_Client object:
//
//  +----------------+
//  |                |
//  | check_deadline |<---+
//  |                |    |
//  +----------------+    | async_wait()
//              |         |
//              +---------+
//
// If the deadline actor determines that the deadline has expired, the socket
// is closed and any outstanding operations are consequently cancelled.
//
// Connection establishment involves trying each endpoint in turn until a
// connection is successful, or the available endpoints are exhausted. If the
// deadline actor closes the socket, the connect actor is woken up and moves to
// the next endpoint.
//
//  +---------------+
//  |               |
//  | start_connect |<---+
//  |               |    |
//  +---------------+    |
//           |           |
//  async_-  |    +----------------+
// connect() |    |                |
//           +--->| handle_connect |
//                |                |
//                +----------------+
//                          :
// Once a connection is     :
// made, the connect        :
// actor forks in two -     :
//                          :
// an actor for reading     :       and an actor for
// inbound messages:        :       sending heartbeats:
//                          :
//  +------------+          :          +-------------+
//  |            |<- - - - -+- - - - ->|             |
//  | start_read |                     | start_write |<---+
//  |            |<---+                |             |    |
//  +------------+    |                +-------------+    | async_wait()
//          |         |                        |          |
//  async_- |    +-------------+       async_- |    +--------------+
//   read_- |    |             |       write() |    |              |
//  until() +--->| handle_read |               +--->| handle_write |
//               |             |                    |              |
//               +-------------+                    +--------------+
//
// The input actor reads messages from the socket, where messages are delimited
// by the newline character. The deadline for a complete message is 30 seconds.
//
// The heartbeat actor sends a heartbeat (a message that consists of a single
// newline character) every 10 seconds. In this example, no deadline is applied
// to message sending.
//

// Example usage:

/*

int main(int argc, char* argv[])
{
  try
  {
    if (argc != 3)
    {
      std::cerr << "Usage: client <host> <port>\n";
      return 1;
    }

    boost::asio::io_context io_context;
    client c(io_context, "127.0.0.1", "6868");

    c.start();

    io_context.run();
  }
  catch (std::exception& e)
  {
    std::cerr << "Exception: " << e.what() << "\n";
  }

  return 0;
}
*/

#endif // __COMMON_DHASH_DHASH_CLIENT_HPP__