// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file test_h5.cpp
/// @date 2023-08-28
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include <iostream>
#include <string>

#include "targetdictionary.hpp"
#include "multilevel/mask_reference.hpp"

#include "H5Cpp.h"
#include <cstdlib>

#include <chrono>

#if defined(DEBUG)
#define DPRINT
#endif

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

    std::vector<bool> types{ true, false };
    std::vector<long long> workload_n //{ 10, 100 };
        { 10, 100, 1000, 10000, 100000, 200000, 300000, 1000000 };

    bool all_good = true;

    for (auto const &it_type : types)
    {
        std::cout << "#########################################################" << std::endl;
        std::cout << "# Test " << (it_type ? "transposed" : "normal") << std::endl;
        for (auto const &it : workload_n)
        {
            std::vector<size_t> timestamps{};
            std::vector<std::vector<vrtlfi::td::UniqueElementTriplet>> vec_vec{};
            size_t timestamp = 1000; // needs to be unique
            std::cout << "- workload[" << it << "]" << std::endl;

            double elapsed_seconds_d = 0.0d;
            double elapsed_seconds_R = 0.0d;
            double elapsed_seconds_C = 0.0d;
            long long sum_triplets = 0;
            std::filesystem::path p{ (const char *)(argv[1]) };
            std::string ds_path = "";
            ds_path += (it_type ? "G_TRANSPOSED/" : "G_NORMAL/");
            ds_path += std::to_string(it) + "/";
            ds_path += "DAT";
            H5_MaskReferenceObject_Handler handler(p,       // path to hdf5 file
                                                   ds_path, // dataset path, will be created if not existing
                                                   true,    // true: truncuate file
                                                   it_type, // true: transposed writes and buffers
                                                   static_cast<size_t>(10e+3)); // (rotate after 10000 elements)
            if (auto ret = handler.init())
            {
                return ret;
            }
            if (handler.get_state() != +MaskReferenceObject_Handler_state_t::MRO_H_IDLE)
            {
                return 1;
            }
            for (int i = 0; i < it; ++i)
            {
                std::vector<vrtlfi::td::UniqueElementTriplet> vec;
                int triplet_len = (rand() % 9) + 1;
#if defined(DPRINT)
                std::cout << "v[" << i << "]: len(" << triplet_len << "): { ";
#endif
                for (int i = triplet_len; i; --i)
                {
                    vrtlfi::td::UniqueElementTriplet n{ static_cast<uint16_t>(rand() % 100),
                                                        static_cast<uint16_t>(rand() % 100),
                                                        static_cast<uint64_t>(rand() % 10000) };
#if defined(DPRINT)
                    std::cout << std::hex << "[" << n.target_id_ << "," << n.element_id_ << "," << n.val_ << "] "
                              << std::dec;
#endif
                    vec.push_back(n);
                    sum_triplets += triplet_len;
                }
#if defined(DPRINT)
                std::cout << " }" << std::endl;
#endif
                vec_vec.push_back(vec);
                timestamps.push_back(timestamp);

                const auto start = std::chrono::steady_clock::now();
                handler.write(vec, timestamp++);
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
#if defined(DPRINT)
            std::cout << "timestamps at[ ";
            for (auto const &it : timestamps)
            {
                std::cout << std::endl << ", " << it;
            }
            std::cout << "]" << std::endl;
#endif
            bool all_good_wl = true;
            for (auto vec_it = vec_vec.begin(); vec_it != vec_vec.end(); ++vec_it)
            {
                auto index = std::distance(vec_vec.begin(), vec_it);
                auto timestamp = timestamps.at(index);

                std::vector<vrtlfi::td::UniqueElementTriplet> rvec{};

                const auto start_R = std::chrono::steady_clock::now();
                if (auto ret = handler.read(rvec, timestamp); ret == timestamp)
                {
                    const auto end_R = std::chrono::steady_clock::now();
                    const std::chrono::duration<double> esR = end_R - start_R;
                    elapsed_seconds_R += esR.count();

                    // compare vectors
                    const auto start_C = std::chrono::steady_clock::now();
                    switch (compare_mros(*vec_it, rvec))
                    {
                    case 1:
#if defined(DPRINT)
                        std::cout << "mro at[" << timestamp << "]: equal" << std::endl;
#endif
                        break;
                    case -1:
                        all_good_wl &= false;
                        std::cout << "mro at[" << timestamp
                                  << "]: <src> in <db> but <db> not in <src> (incomplete write or loadback)"
                                  << std::endl;
                        if (break_after_first)
                        {
                            return -1;
                        }
                        break;
                    case -2:
                        all_good_wl &= false;
                        std::cout << "mro at[" << timestamp
                                  << "]: <db> in <src> but <src> not in <db> (incomplete write or loadback)"
                                  << std::endl;
                        if (break_after_first)
                        {
                            return -1;
                        }
                        break;
                    default: // case 0:
                        all_good_wl &= false;
                        std::cout << "mro at[" << timestamp << "]: <db> not in <src> and <src> not in <db> (wrong)"
                                  << std::endl;
                        if (break_after_first)
                        {
                            return -1;
                        }
                        break;
                    }
                    const auto end_C = std::chrono::steady_clock::now();
                    const std::chrono::duration<double> esC = end_C - start_C;
                    elapsed_seconds_C += esC.count();
                }
                else
                {
                    all_good_wl &= false;
                    std::cout << "mro at[" << timestamp << "]: failed to read from <db>" << std::endl;
                    if (break_after_first)
                    {
                        return -1;
                    }
                }
            }
            std::cout << "- workload[" << it << "]: READ-back done." << std::endl;

            std::cout << double(it) / elapsed_seconds_d << "e/s @ " << elapsed_seconds_d << "s "
                      << "->flush(): " << elapsed_seconds.count() << "\n";

            double bps_mem = double(sum_triplets * sizeof(vrtlfi::td::UniqueElementTriplet)) / elapsed_seconds_d;
            double bps_h5io = double(sum_triplets * sizeof(vrtlfi::td::UniqueElementTriplet)) / elapsed_seconds.count();
            double bps_read = double(sum_triplets * sizeof(vrtlfi::td::UniqueElementTriplet)) / elapsed_seconds_R;
            double bps_compare = double(sum_triplets * sizeof(vrtlfi::td::UniqueElementTriplet)) / elapsed_seconds_C;

            std::cout << bps_mem << "- bps_mem: " << "bytes per second in-memory." << std::endl;
            std::cout << bps_h5io << "- bps_vbps_h5ioec: " << "bytes per second to H5" << std::endl;
            std::cout << bps_read << "- bps_read" << "bytes per second READ (mro wise)" << std::endl;
            std::cout << bps_compare << "- bps_compare" << "bytes per second COMPARE (mro wise)" << std::endl;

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
