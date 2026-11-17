// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file test_h5_ds_io.cpp
/// @date 2023-09-06
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include <iostream>
#include <string>

#include "util/h5_helper.hpp"

#include "H5Cpp.h"
#include <cstdlib>

#include <chrono>

#if defined(DEBUG)
#define DPRINT
#endif

typedef struct __attribute__((packed, aligned(4))) base_type_t
{
    uint16_t a_;
    uint8_t b_;
    uint32_t c_;
} base_type_t;

bool compare_base_type_t(base_type_t const &lhs, base_type_t const &rhs)
{
    return (lhs.a_ == rhs.a_) && (lhs.b_ == rhs.b_) && (lhs.c_ == rhs.c_);
}

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        return 1;
    }
    bool break_after_first = false;
    if (argc >= 3)
    {
        break_after_first = std::string(argv[2]) == "1";
    }

    srand((unsigned)time(NULL));

    std::vector<long long> workload_n //{ 10, 100 };
        { 10, 100, 1000, 10000, 100000, 200000, 300000, 1000000 };

    bool all_good = true;

    std::filesystem::path p{ (const char *)(argv[1]) };
    if (true)
    {
        auto file = H5::H5File(p.c_str(), H5F_ACC_TRUNC);
        // gets closed on destruction
    }

    // for (auto const &it_type : types)
    {
        std::cout << "#########################################################" << std::endl;
        std::cout << "# Test " << std::endl;
        for (auto const &it : workload_n)
        {
            std::vector<size_t> timestamps{};
            size_t timestamp = 1000; // needs to be unique
            std::cout << "- workload[" << it << "]" << std::endl;

            double elapsed_seconds_d = 0.0d;
            double elapsed_seconds_R = 0.0d;
            double elapsed_seconds_C = 0.0d;
            long long sum_triplets = 0;
            std::filesystem::path g{ std::to_string(it) };
            std::string ds_name = "DATA";
            fivp::util::H5_DatasetHelper<base_type_t> handler(
                p /*h5 file path*/, g /*group name*/,
                ds_name,                     // name of dataset
                true,                        // true: truncuate file
                static_cast<size_t>(10e+3)); // (rotate after 10000 elements)

            handler.init_base_element_type(
                [](H5::CompType &h5_element_t) -> int
                {
                    h5_element_t.insertMember("a", HOFFSET(base_type_t, a_), H5::PredType::NATIVE_UINT16);
                    h5_element_t.insertMember("b", HOFFSET(base_type_t, b_), H5::PredType::NATIVE_UINT8);
                    h5_element_t.insertMember("c", HOFFSET(base_type_t, c_), H5::PredType::NATIVE_UINT32);
                    return 0;
                });

            if (handler.get_state() != +MaskReferenceObject_Handler_state_t::MRO_H_IDLE)
            {
                return 1;
            }
            std::vector<base_type_t> vec;
            for (int i = 0; i < it; ++i)
            {
                base_type_t n{ .a_ = static_cast<uint16_t>(rand() % 0xffff),
                               .b_ = static_cast<uint8_t>(rand() % 0xff),
                               .c_ = static_cast<uint32_t>(rand() % 0xffffffff) };
                vec.push_back(n);

                const auto start = std::chrono::steady_clock::now();
                handler.write(vec.back());
                const auto end = std::chrono::steady_clock::now();
                const std::chrono::duration<double> elapsed_seconds = end - start;
                elapsed_seconds_d += elapsed_seconds.count();
            }
            const auto start = std::chrono::steady_clock::now();
            handler.flush();
            const auto end = std::chrono::steady_clock::now();
            const std::chrono::duration<double> elapsed_seconds = end - start;

            std::cout << "- workload[" << it << "]: Write done." << std::endl;
            std::cout << "- workload[" << it << "]: start READ-back." << std::endl;
            // READ-BACK and check

            bool all_good_wl = true;
            for (auto vec_it = vec.begin(); vec_it != vec.end(); ++vec_it)
            {
                auto index = std::distance(vec.begin(), vec_it);

                base_type_t rdata{};
                const auto start_R = std::chrono::steady_clock::now();
                if (auto ret = handler.read(rdata, index); ret == 0)
                {
                    const auto end_R = std::chrono::steady_clock::now();
                    const std::chrono::duration<double> esR = end_R - start_R;
                    elapsed_seconds_R += esR.count();
                    if (compare_base_type_t(rdata, *vec_it))
                    {
                    }
                    else
                    {
                        all_good_wl &= false;
                        std::cout << "vec at[" << index << "]: unequal (incomplete write or loadback)" << std::endl;
                        return -1;
                    }
                }
                else
                {
                    all_good_wl &= false;
                    std::cout << "vec at[" << index << "]: failed to read from <db>" << std::endl;
                    if (break_after_first)
                    {
                        return -1;
                    }
                }
            }
            std::cout << "- workload[" << it << "]: READ-back done." << std::endl;

            std::cout << double(it) / elapsed_seconds_d << "e/s @ " << elapsed_seconds_d << "s "
                      << "->flush(): " << elapsed_seconds.count() << "\n";

            double bps_mem = double(sum_triplets * sizeof(base_type_t)) / elapsed_seconds_d;
            double bps_h5io = double(sum_triplets * sizeof(base_type_t)) / elapsed_seconds.count();
            double bps_read = double(sum_triplets * sizeof(base_type_t)) / elapsed_seconds_R;

            std::cout << bps_mem << "- bps_mem: " << "bytes per second in-memory." << std::endl;
            std::cout << bps_h5io << "- bps_vbps_h5ioec: " << "bytes per second to H5" << std::endl;
            std::cout << bps_read << "- bps_read" << "bytes per second READ (mro wise)" << std::endl;

            if (break_after_first)
                break;
            if (all_good_wl)
            {
                std::cout << "... all tests passed." << std::endl;
            }
            all_good &= all_good_wl;
        }
    }
    if (all_good)
    {
        std::cout << "... all tests passed." << std::endl;
    }
    return (all_good == true) ? 0 : 1;
}
