#include "dhash/dhash_server.hpp"
#include "dhash/dhash_client.hpp"
#include "util/h5_helper.hpp"
#include "H5Cpp.h"

#include <iostream>
#include <iomanip>
#include <string>
#include <cstdlib>
#include <chrono>

#include "dhash/dhash.hpp"

std::string get_help(void)
{
    return "Usage:\n\tdhash_serv tcp_port h5_filepath";
}

// int _1_test_dhash_cache(boost::asio::io_context &io_context, std::string const &tcp_port)
int _1_test_dhash_cache(std::string const &tcp_port)
{
    try
    {
        boost::asio::io_context io_context;
        dhash::TCP_Client c(io_context, "127.0.0.1", tcp_port);
        c.start();

        dhash::Response rsp;
        dhash::Request req;
        req.payload_ = {
            .sim_sys_hash_ = 1,      ///< the hashed system state
            .sim_vrtl_hash_ = 2,     ///< the hashed vRTL
            .sim_current_cycle_ = 3, ///< the current simulation cycle of the client
            .sim_exp_nmb_ = 3        ///< the experiment number that sent the request.
        };

        // first a simple read-only check on a presumably empty MRO repo. We expect it to NOT_FOUND respond
        req.type_ = dhash::Request::type_t::CHECK_RO;
        rsp = c.try_mro_blocking(req);
        std::cout << "[0] CHECK_RO: ...\n" << req;
        if (rsp.type_ != dhash::Response::type_t::NOT_FOUND)
        {
            std::cerr << "FAIL.\n" << rsp << std::endl;
            return 1;
        }
        std::cout << "pass.\n" << rsp << std::endl;
        std::cout << "==============================================";
        // now a modifying check on a presumably still empty MRO repo. We expect it to NOT_FOUND respond again
        req.type_ = dhash::Request::type_t::CHECK_MODIFY_MRO;
        rsp = c.try_mro_blocking(req);
        std::cout << "[1] CHECK_MODIFY_MRO: ...\n" << req;
        if (rsp.type_ != dhash::Response::type_t::NOT_FOUND)
        {
            std::cerr << "FAIL.\n" << rsp << std::endl;
            return 2;
        }
        std::cout << "pass.\n" << rsp << std::endl;
        std::cout << "==============================================";
        // now another read-only check on a presumably empty MRO repo. We expect it to NOT_FOUND respond
        req.type_ = dhash::Request::type_t::CHECK_RO;
        rsp = c.try_mro_blocking(req);
        std::cout << "[2] CHECK_RO (existing MRO): ...\n" << req;
        if (rsp.type_ != dhash::Response::type_t::FOUND)
        {
            std::cerr << "FAIL.\n" << rsp << std::endl;
            return 3;
        }
        std::cout << "pass.\n" << rsp << std::endl;
        std::cout << "==============================================" << std::endl;
        // io_context.run();
        c.stop();
    }
    catch (std::exception &e)
    {
        std::cerr << e.what() << std::endl;
        return -1;
    }

    return 0;
}

#define NTHREADS 3
#define NREQUESTS 5
// int _2_test_dhash_cache(boost::asio::io_context &io_context, std::string const &tcp_port)
int _2_test_dhash_cache(std::string const &tcp_port)
{
    bool res_table[NTHREADS][NREQUESTS] = {};
    double times_table[NTHREADS][NREQUESTS] = {};

    std::size_t wl_threads[NTHREADS] = { 1, 10, 100 };
    // std::size_t wl_threads[1] = { 100 };
    std::size_t wl_requests[NREQUESTS] = { 100, 1000, 10000, 100000, 1000000 };
    // std::size_t wl_requests[1] = { 1000 };

    for (int T = 0; T < NTHREADS; ++T)
    {
        std::size_t n_threads = wl_threads[T];

        for (int R = 0; R < NREQUESTS; ++R)
        {
            const auto start = std::chrono::steady_clock::now();

            std::size_t n_requests = wl_requests[R] / n_threads; // equal amount of requests per threads
            std::vector<std::thread> ts;
            for (int i = 0; i < n_threads; ++i)
            {
                auto t = std::thread(
                    [&](void) -> void
                    {
                        bool res = true;
                        boost::asio::io_context io_context;
                        dhash::TCP_Client c(io_context, "127.0.0.1", tcp_port);
                        c.start();

                        for (int nr = 0; nr < n_requests; ++nr)
                        {
                            dhash::Response rsp;
                            dhash::Request req;
                            req.type_ = dhash::Request::type_t::NONE;
                            rsp = c.try_mro_blocking(req);
                        }

                        c.stop();
                    });
                ts.push_back(std::move(t));
            }
            for (auto &t : ts)
                t.join();

            const auto end = std::chrono::steady_clock::now();
            const std::chrono::duration<double> elapsed_seconds = end - start;
            times_table[T][R] = elapsed_seconds.count();
        }
    }

    std::cout << "measured times:" << std::endl;
    for (int R = 0; R < NREQUESTS; ++R)
        for (int T = 0; T < NTHREADS; ++T)
            std::cout << "NREQUESTS[" << wl_requests[R] << "]" << " from NTHREADS[" << wl_threads[T]
                      << "]: " << times_table[T][R] << "s\n";

    return 0;
}

#define NCACHE_SIZE 5
#define NLOOKUPS 3
// int _3_test_dhash_cache(boost::asio::io_context &io_context, std::string const &tcp_port, dhash::DhashCache &cache)
int _3_test_dhash_cache(std::string const &tcp_port, dhash::DhashCache &cache)
{
    double times_table[NCACHE_SIZE][NLOOKUPS] = {};
    srand((unsigned)time(NULL));

    std::size_t wl_cache_sizes[NCACHE_SIZE] = { 100, 1000, 10000, 100000, 1000000 };
    std::size_t wl_lookup_sizes[NLOOKUPS] = { 100, 1000, 10000 };

    for (int C = 0; C < NCACHE_SIZE; ++C)
    {
        std::size_t cache_size = wl_cache_sizes[C];
        cache.reset_cache();

        bool res = true;
        std::size_t exp_nmb = 0;
        boost::asio::io_context io_context;
        dhash::TCP_Client client(io_context, "127.0.0.1", tcp_port);
        client.start();

        dhash::Response rsp;
        dhash::Request req;
        req.type_ = dhash::Request::type_t::CHECK_MODIFY_MRO;
        for (int c = 0; c < cache_size; ++c)
        {
            req.payload_ = {
                .sim_sys_hash_ = std::size_t(rand()),      ///< the hashed system state
                .sim_vrtl_hash_ = std::size_t(rand()),     ///< the hashed vRTL
                .sim_current_cycle_ = std::size_t(rand()), ///< the current simulation cycle of the client
                .sim_exp_nmb_ = exp_nmb++                  ///< the experiment number that sent the request.
            };
            rsp = client.try_mro_blocking(req);

            if (req.id_ != rsp.req_id_)
            {
                std::cerr << "Request/Response pair mismatching IDs:\n"
                          << "req:\n"
                          << req << "rsp:\n"
                          << rsp << std::endl;
                return 1;
            }

            if (rsp.type_ != dhash::Response::type_t::FOUND && rsp.type_ != dhash::Response::type_t::NOT_FOUND)
            {
                std::cerr << "Response indicates error:\n"
                          << "req:\n"
                          << req << "rsp:\n"
                          << rsp << std::endl;
                return 2;
            }
        }

        for (int L = 0; L < NLOOKUPS; ++L)
        {
            const auto start = std::chrono::steady_clock::now();
            req.type_ = dhash::Request::type_t::CHECK_RO;
            for (int l = 0; l < wl_lookup_sizes[L]; ++l)
            {
                req.payload_ = {
                    .sim_sys_hash_ = std::size_t(rand()),      ///< the hashed system state
                    .sim_vrtl_hash_ = std::size_t(rand()),     ///< the hashed vRTL
                    .sim_current_cycle_ = std::size_t(rand()), ///< the current simulation cycle of the client
                    .sim_exp_nmb_ = exp_nmb++                  ///< the experiment number that sent the request.
                };
                rsp = client.try_mro_blocking(req);
            }
            const auto end = std::chrono::steady_clock::now();
            const std::chrono::duration<double> elapsed_seconds = end - start;

            times_table[C][L] = elapsed_seconds.count();
        }
        client.stop();
    }

    std::cout << "measured times:" << std::endl;
    for (int L = 0; L < NLOOKUPS; ++L)
        for (int C = 0; C < NCACHE_SIZE; ++C)
            std::cout << "NLOOKUPS[" << wl_lookup_sizes[L] << "]" << " from NCACHE_SIZE[" << wl_cache_sizes[C]
                      << "]: " << times_table[C][L] << "s\n";

    return 0;
}

#define CACHE_SIZE 100000
// int _4_test_dhash_cache(boost::asio::io_context &io_context, std::string const &tcp_port, dhash::TCP_Server &server)
int _4_test_dhash_cache(std::string const &tcp_port, dhash::TCP_Server &server)
{
    std::cout << "Testing for a DhashCache size [" << CACHE_SIZE << "] " << std::endl;
    server.workload_.reset_cache();

    std::size_t exp_nmb = 0;
    boost::asio::io_context io_context;
    dhash::TCP_Client client(io_context, "127.0.0.1", tcp_port);
    client.start();

    dhash::Response rsp;
    dhash::Request req;
    req.type_ = dhash::Request::type_t::CHECK_MODIFY_MRO;
    for (int c = 0; c < CACHE_SIZE; ++c)
    {
        req.payload_ = {
            .sim_sys_hash_ = std::size_t(rand()),      ///< the hashed system state
            .sim_vrtl_hash_ = std::size_t(rand()),     ///< the hashed vRTL
            .sim_current_cycle_ = std::size_t(rand()), ///< the current simulation cycle of the client
            .sim_exp_nmb_ = exp_nmb++                  ///< the experiment number that sent the request.
        };
        rsp = client.try_mro_blocking(req);

        if (req.id_ != rsp.req_id_)
        {
            std::cerr << "Request/Response pair mismatching IDs:\n"
                      << "req:\n"
                      << req << "rsp:\n"
                      << rsp << std::endl;
            return 1;
        }

        if (rsp.type_ != dhash::Response::type_t::FOUND && rsp.type_ != dhash::Response::type_t::NOT_FOUND)
        {
            std::cerr << "Response indicates error:\n"
                      << "req:\n"
                      << req << "rsp:\n"
                      << rsp << std::endl;
            return 2;
        }
    }

    std::filesystem::path p{ "dhash_test.h5" };
    {
        auto file = H5::H5File(p.c_str(), H5F_ACC_TRUNC);
    }

    dhash::DhashCache::cache_t in_data = server.workload_.cache_;
    std::cout << "Store Dhash Cache to H5...";
    {
        const auto start = std::chrono::steady_clock::now();
        server.save_workload(p);
        const auto end = std::chrono::steady_clock::now();
        const std::chrono::duration<double> elapsed_seconds = end - start;
        std::cout << "done. Store time: " << elapsed_seconds.count() << " s" << std::endl;
    }
    server.workload_.reset_cache();
    if (!server.workload_.cache_.empty())
    {
        std::cerr << "Reset of server DhashCache failed!" << std::endl;
        return 3;
    }
    std::cout << "Restore Dhash Cache from H5...";
    {
        const auto start = std::chrono::steady_clock::now();
        server.restore_workload(p);
        if (server.workload_.cache_.empty())
        {
            std::cerr << "Restore of server DhashCache failed!. Empty dataset" << std::endl;
            return 4;
        }
        const auto end = std::chrono::steady_clock::now();
        const std::chrono::duration<double> elapsed_seconds = end - start;
        std::cout << "done. Restore time: " << elapsed_seconds.count() << " s" << std::endl;
    }
    for (auto const &[sys_hash, inner_map] : in_data)
    {
        for (auto const &[vrtl_hash, payload] : inner_map)
        {
            dhash::DhashCache::req_pay_t req_payload{ sys_hash, vrtl_hash, payload.match_sim_cycle_,
                                                      payload.match_exp_nmb_ };
            dhash::Response rsp = server.workload_.check_update<false>(
                req_payload); // we use the query method because why not. Check it here too
            if (rsp.type_ != dhash::Response::type_t::FOUND)
            {
                std::cerr << "Restore of server DhashCache failed!. Could not find data for...\nreq:\n"
                          << "    # sys_hash[" << sys_hash << "]\n"
                          << "    #vrtl_hash[" << vrtl_hash << "]" << std::endl;
                return 5;
            }
            if (rsp.payload_.match_sim_cycle_ != payload.match_sim_cycle_)
            {
                std::cerr << "Restore of server DhashCache failed!. failed to retrieve correct sim cycle." << std::endl;
                return 6;
            }
            if (rsp.payload_.match_exp_nmb_ != payload.match_exp_nmb_)
            {
                std::cerr << "Restore of server DhashCache failed!. failed to retrieve correct experiment number."
                          << std::endl;
                return 7;
            }
        }
    }

    client.stop();

    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 3)
    {
        std::cerr << "Not enough arguments!" << std::endl;
        std::cout << get_help() << std::endl;
        return 1;
    }
    else if (std::string(argv[1]) == "-h" || std::string(argv[1]) == "--help")
    {
        std::cout << get_help() << std::endl;
        return 0;
    }

    std::string tcp_port = argv[1];
    std::filesystem::path p{ (const char *)(argv[2]) };

    boost::asio::io_context io_context;
    dhash::TCP_Server server(io_context, tcp_port);

    auto io_thread = std::thread(
        [&](void) -> void
        {
            try
            {
                io_context.run();
            }
            catch (std::exception &e)
            {
                std::cerr << e.what() << std::endl;
            }
            // trace("Service has finished");
        });

    if (false)
    {
        std::cout << "##################################" << std::endl;
        std::cout << "# Test 1: Simple Dhash Cache I/O #" << std::endl;
        const auto start = std::chrono::steady_clock::now();
        int rval = _1_test_dhash_cache(tcp_port);
        const auto end = std::chrono::steady_clock::now();
        const std::chrono::duration<double> elapsed_seconds = end - start;
        std::cout << "full timing: " << elapsed_seconds.count() << " s" << std::endl;
        std::cout << "# Test 1: " << ((rval == 0) ? "pass." : "FAIL.") << std::endl;
        std::cout << "##################################" << std::endl;
    }

    if (false)
    {
        std::cout << "##########################################" << std::endl;
        std::cout << "# Test 2: I/O Random Access no Caching   #" << std::endl;
        const auto start = std::chrono::steady_clock::now();
        int rval = _2_test_dhash_cache(tcp_port);
        const auto end = std::chrono::steady_clock::now();
        const std::chrono::duration<double> elapsed_seconds = end - start;
        std::cout << "full timing: " << elapsed_seconds.count() << " s" << std::endl;
        std::cout << "# Test 2: " << ((rval == 0) ? "pass." : "FAIL.") << std::endl;
        std::cout << "##########################################" << std::endl;
    }

    if (false)
    {
        std::cout << "#######################################################" << std::endl;
        std::cout << "# Test 3: Randomly fill cache test with random hashes #" << std::endl;
        const auto start = std::chrono::steady_clock::now();
        int rval = _3_test_dhash_cache(tcp_port, server.workload_);
        const auto end = std::chrono::steady_clock::now();
        const std::chrono::duration<double> elapsed_seconds = end - start;
        std::cout << "full timing: " << elapsed_seconds.count() << " s" << std::endl;
        std::cout << "# Test 3: " << ((rval == 0) ? "pass." : "FAIL.") << std::endl;
        std::cout << "#######################################################" << std::endl;
    }

    // if(false)
    {
        std::cout << "#####################################" << std::endl;
        std::cout << "# Test 4: Save/Restore to/from HDF5 #" << std::endl;
        const auto start = std::chrono::steady_clock::now();
        int rval = _4_test_dhash_cache(tcp_port, server);
        const auto end = std::chrono::steady_clock::now();
        const std::chrono::duration<double> elapsed_seconds = end - start;
        std::cout << "full timing: " << elapsed_seconds.count() << " s" << std::endl;
        std::cout << "# Test 4: " << ((rval == 0) ? "pass." : "FAIL.") << std::endl;
        std::cout << "#######################################################" << std::endl;
    }

    server.stop();

    io_thread.join();

    return 0;
}