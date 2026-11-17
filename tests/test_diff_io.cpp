// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file test_diff_io.cpp
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include "targetdictionary.hpp"
#include "multilevel/mask_reference.hpp"
#include "diff/diff_io.hpp"
#include "dhash/dhash.hpp"
// #include "util/utility.hpp"

#include <chrono>
#include <iostream>
#include <random>

#define N 8
size_t Ns[N] = { 1, 10, 100 };
size_t seeds[N];
std::chrono::duration<double> times[N];

std::vector<std::pair<size_t, size_t>> seed_hashes;

int main(int argc, char **argv)
{
    bool ok = true;

    std::filesystem::path p{ "test_diff_io.h5" };
    {
        auto file = H5::H5File(p.c_str(), H5F_ACC_TRUNC);
    }

    {
        std::mt19937 gen;
        std::uniform_int_distribution dist_tid(0, (int)255);
        std::uniform_int_distribution dist_bid(0, (int)255);
        std::uniform_int_distribution dist_diff_val(0, (int)10000);
        std::uniform_int_distribution dist_diff_length(0, 100);
        std::size_t timesteps = 0;

        Diff_IO_Handler h(/*std::filesystem::path const &fpath:*/
                          "test_diff_io.h5", "A", "adiff");
        for (const auto n : Ns)
        {
            auto diff_size = (std::size_t)dist_diff_length(gen);
            std::cout << "generating diff of size[" << diff_size << "]" << std::endl;

            std::vector<vrtlfi::td::UniqueElementTriplet> Xs{};
            Xs.resize(diff_size);
            for (auto &x : Xs)
            {
                x.target_id_ = (uint16_t)dist_tid(gen);
                x.element_id_ = (uint16_t)dist_bid(gen);
                x.val_ = dist_diff_val(gen);
            }
            std::size_t dhash = fivp::hash_mro(timesteps, Xs);
            h.write(dhash, std::move(Xs), timesteps);
            timesteps += 1000;
        }

    } // delete of Diff_IO_Handler should invoke flush to file

    return ok == false;
}