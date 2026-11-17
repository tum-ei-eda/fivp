// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file test_dhash.cpp
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include "targetdictionary.hpp"
#include "multilevel/mask_reference.hpp"
#include "dhash/dhash.hpp"
// #include "util/utility.hpp"

#include <chrono>
#include <iostream>

#define N 8
size_t Ns[N] = { 1, 10, 100, 1000, 10000, 100000, 1000000, 10000000 };
size_t seeds[N];
std::chrono::duration<double> times[N];

std::vector<std::pair<size_t, size_t>> seed_hashes;

int main(int argc, char **argv)
{
    bool ok = true;
    std::cout << "Test empty triplet vector hash==0: ..." << std::endl;
    std::vector<vrtlfi::td::UniqueElementTriplet> evec{};
    std::size_t evec_hash = fivp::hash_mro(0, evec);
    ok &= evec_hash == 0;
    std::cout << (ok ? "pass." : "FAIL!") << " hash({}) = " << evec_hash << std::endl;
    std::cout << "================================================" << std::endl;

    srand((unsigned)time(NULL));
    for (int s = 0; s < N; ++s)
    {
        std::pair<size_t, size_t> sh;
        sh.first = rand();

        seed_hashes.push_back(sh);
    }

    auto seed_hashes_check = seed_hashes;

    auto do_seeded_hashes = [&](auto &shs) -> void
    {
        int i = 0;
        for (auto &[seed, hash] : shs)
        {
            srand(seed);
            std::vector<vrtlfi::td::UniqueElementTriplet> mro_vec_;
            for (int n = 0; n < Ns[i]; ++n)
                mro_vec_.push_back(
                    { static_cast<uint16_t>(rand()), static_cast<uint16_t>(rand()), static_cast<uint64_t>(rand()) });
            const auto start = std::chrono::steady_clock::now();
            hash = fivp::hash_mro(0, mro_vec_);
            times[i] = std::chrono::steady_clock::now() - start;
            ++i;
        }
    };

    do_seeded_hashes(seed_hashes);
    do_seeded_hashes(seed_hashes_check);

    for (int i = 0; i < N; ++i)
    {
        bool is_ok = true;
        if (seed_hashes[i].first != seed_hashes_check[i].first)
        {
            is_ok &= false;
        }
        else
        {
            if (seed_hashes[i].second != seed_hashes_check[i].second)
            {
                is_ok &= false;
            }
        }

        std::cout << "s[" << seed_hashes[i].first << "] " << (is_ok ? "==" : "!=") << " s["
                  << seed_hashes_check[i].first << "]" << std::endl
                  << "h[" << seed_hashes[i].second << "] " << (is_ok ? "==" : "!=") << " h["
                  << seed_hashes_check[i].second << "]" << std::endl
                  << "============================================================================" << std::endl;

        ok &= is_ok;
    }

    std::cout << (ok ? "PASS" : "FAIL") << std::endl;

    for (int i = 0; i < N; ++i)
    {
        for (int ii = i; ii < N; ++ii)
            std::cout << " ";
        std::cout << "hash UETs[" << Ns[i]
                  << "]: " << std::chrono::duration_cast<std::chrono::nanoseconds>(times[i]).count() << " ns"
                  << std::endl;
    }

    return ok == false;
}