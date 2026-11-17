// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file test_memdiff.cpp
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include <chrono>
#include <iostream>
#include <random>
#include <array>
#include <vector>

#define MSIZE 0x10000000
#define NDIFFS 0x100000
#define N 5
std::array<std::string const, N> TESTS{ "vec[u08]_ranged_loop[u08]", "vec[u08]_ranged_loop[u64]",
                                        "vec[u64]_ranged_loop[u64]", "vec[u08]_stlmismatch", "vec[u64]_stlmismatch" };

int main(int argc, char **argv)
{
    int test_cnt = 0;
    // TEST 0 //////////////////////////////////////////////////////////////////////////////////////////////
    {
        std::cout << "prepare test vectors... ";
        ///////////////////////////////////////////////////////////////////////////////////////////////
        // prepare vectors and some diffs between them
        std::vector<uint8_t> v1;
        v1.resize(MSIZE);
        std::vector<uint8_t> v2 = v1;
        srand((unsigned)time(NULL));
        std::vector<std::pair<std::size_t, std::size_t>> diffs;
        diffs.resize(NDIFFS);
        for (auto &[off, dif] : diffs)
        {
            off = static_cast<std::size_t>(rand() % MSIZE) & (~0x3); // norm to 64-bit addresses
            dif = static_cast<std::size_t>(rand() % 0xFF);
            *((std::size_t *)(v2.data() + off)) ^= dif;
        }
        std::cout << "done." << std::endl;

        std::cout << "run test [" << TESTS[test_cnt] << "] ..." << std::endl;
        std::vector<std::pair<std::size_t, uint8_t>> found_diffs;
        const auto start = std::chrono::steady_clock::now();
        for (std::size_t rel_off = 0; rel_off < v1.size(); ++rel_off)
        {
            uint8_t d = *(v1.data() + rel_off) ^ *(v2.data() + rel_off);
            if (d)
            {
                found_diffs.push_back({ rel_off, d });
                //++byte_diff_cntr;
            }
        }
        const auto end = std::chrono::steady_clock::now();
        const std::chrono::duration<double> elapsed_seconds = end - start;

        for (auto &[off, dif] : found_diffs)
            v2[off] ^= dif;

        if (v1 != v2) // byte_diff_cntr != NDIFFS)
        {
            std::cout << "failed!" << std::endl;
            return 1;
        }
        std::cout << "done in [" << elapsed_seconds.count() << " s]" << std::endl;
    }
    ////////////////////////////////////////////////////////////////////////////////////////////////////////
    ++test_cnt;
    // TEST 1 //////////////////////////////////////////////////////////////////////////////////////////////
    {
        std::cout << "prepare test vectors... ";
        ///////////////////////////////////////////////////////////////////////////////////////////////
        // prepare vectors and some diffs between them
        std::vector<uint8_t> v1;
        v1.resize(MSIZE);
        std::vector<uint8_t> v2 = v1;
        srand((unsigned)time(NULL));
        std::vector<std::pair<std::size_t, std::size_t>> diffs;
        diffs.resize(NDIFFS);
        for (auto &[off, dif] : diffs)
        {
            off = static_cast<std::size_t>(rand() % MSIZE) & (~0x3); // norm to 64-bit addresses
            dif = static_cast<std::size_t>(rand() % 0xFF);
            *((std::size_t *)(v2.data() + off)) ^= dif;
        }
        std::cout << "done." << std::endl;

        std::cout << "run test [" << TESTS[test_cnt] << "] ..." << std::endl;
        std::vector<std::pair<std::size_t, uint64_t>> found_diffs;
        const auto start = std::chrono::steady_clock::now();
        for (std::size_t rel_off = 0; rel_off < v1.size(); rel_off += 8)
        {
            uint64_t d = *((uint64_t *)(v1.data() + rel_off)) ^ *((uint64_t *)(v2.data() + rel_off));
            if (d)
            {
                found_diffs.push_back({ rel_off, d });
            }
        }
        const auto end = std::chrono::steady_clock::now();
        const std::chrono::duration<double> elapsed_seconds = end - start;
        for (auto &[off, dif] : found_diffs)
            *((uint64_t *)(v2.data() + off)) ^= dif;

        if (v1 != v2) // byte_diff_cntr != NDIFFS)
        {
            std::cout << "failed!" << std::endl;
            return 1;
        }
        std::cout << "done in [" << elapsed_seconds.count() << " s]" << std::endl;
    }
    ////////////////////////////////////////////////////////////////////////////////////////////////////////
    ////////////////////////////////////////////////////////////////////////////////////////////////////////
    ++test_cnt;
    // TEST 2 //////////////////////////////////////////////////////////////////////////////////////////////
    {
        std::cout << "prepare test vectors... ";
        ///////////////////////////////////////////////////////////////////////////////////////////////
        // prepare vectors and some diffs between them
        std::vector<uint64_t> v1;
        v1.resize(MSIZE / 8);
        std::vector<uint64_t> v2 = v1;
        srand((unsigned)time(NULL));
        std::vector<std::pair<std::size_t, std::size_t>> diffs;
        diffs.resize(NDIFFS);
        for (auto &[off, dif] : diffs)
        {
            off = static_cast<std::size_t>(rand() % (MSIZE / 8)); // norm to 64-bit addresses
            dif = static_cast<std::size_t>(rand() % 0xFF);
            *((std::size_t *)(v2.data() + off)) ^= dif;
        }
        std::cout << "done." << std::endl;

        std::cout << "run test [" << TESTS[test_cnt] << "] ..." << std::endl;
        std::vector<std::pair<std::size_t, uint64_t>> found_diffs;
        const auto start = std::chrono::steady_clock::now();
        for (std::size_t rel_off = 0; rel_off < v1.size(); ++rel_off)
        {
            uint64_t d = v1[rel_off] ^ v2[rel_off]; //*(v1.data() + rel_off) ^ *(v2.data() + rel_off);
            if (d)
            {
                found_diffs.push_back({ rel_off, d });
            }
        }
        const auto end = std::chrono::steady_clock::now();
        const std::chrono::duration<double> elapsed_seconds = end - start;
        for (auto &[off, dif] : found_diffs)
            v2[off] ^= dif;

        if (v1 != v2) // byte_diff_cntr != NDIFFS)
        {
            std::cout << "failed!" << std::endl;
            return 1;
        }
        std::cout << "done in [" << elapsed_seconds.count() << " s]" << std::endl;
    }
    ////////////////////////////////////////////////////////////////////////////////////////////////////////
    ++test_cnt;
    // TEST 3 //////////////////////////////////////////////////////////////////////////////////////////////
    {
        std::cout << "prepare test vectors... ";
        ///////////////////////////////////////////////////////////////////////////////////////////////
        // prepare vectors and some diffs between them
        std::vector<uint8_t> v1;
        v1.resize(MSIZE);
        std::vector<uint8_t> v2 = v1;
        srand((unsigned)time(NULL));
        std::vector<std::pair<std::size_t, std::size_t>> diffs;
        diffs.resize(NDIFFS);
        for (auto &[off, dif] : diffs)
        {
            off = static_cast<std::size_t>(rand() % (MSIZE)); // norm to 64-bit addresses
            dif = static_cast<std::size_t>(rand() % 0xFF);
            *((std::size_t *)(v2.data() + off)) ^= dif;
        }
        std::cout << "done." << std::endl;

        std::cout << "run test [" << TESTS[test_cnt] << "] ..." << std::endl;

        std::vector<std::pair<std::size_t, uint8_t>> found_diffs;
        const auto start = std::chrono::steady_clock::now();
        using iter_t = std::vector<uint8_t>::iterator;
        std::pair<iter_t, iter_t> mm_pair{ v1.begin(), v2.begin() };
        while (mm_pair.first != v1.end())
        {
            mm_pair = std::mismatch(mm_pair.first, v1.end(), mm_pair.second, v2.end());

            if (mm_pair.first == v1.end())
            {
                break;
            }
            else
            {
                uint8_t d = *(mm_pair.first) ^ *(mm_pair.second);
                std::size_t dist1 = std::distance(v1.begin(), mm_pair.first);
                std::size_t dist2 = std::distance(v2.begin(), mm_pair.second);
                // std::cout << "dist1[" << dist1 << "]" << " dist2[" << dist2 << "]" << std::endl;
                if (dist1 != dist2)
                    return 2;
                found_diffs.push_back({ dist1, d });

                ++mm_pair.first;
                ++mm_pair.second;
            }
        }

        const auto end = std::chrono::steady_clock::now();
        const std::chrono::duration<double> elapsed_seconds = end - start;
        for (auto &[off, dif] : found_diffs)
            v2[off] ^= dif;

        if (v1 != v2) // byte_diff_cntr != NDIFFS)
        {
            std::cout << "failed!" << std::endl;
            return 1;
        }
        std::cout << "done in [" << elapsed_seconds.count() << " s]" << std::endl;
    }
    ////////////////////////////////////////////////////////////////////////////////////////////////////////
    ////////////////////////////////////////////////////////////////////////////////////////////////////////
    ++test_cnt;
    // TEST 4 //////////////////////////////////////////////////////////////////////////////////////////////
    {
        std::cout << "prepare test vectors... ";
        ///////////////////////////////////////////////////////////////////////////////////////////////
        // prepare vectors and some diffs between them
        std::vector<uint64_t> v1;
        v1.resize(MSIZE / 8);
        std::vector<uint64_t> v2 = v1;
        srand((unsigned)time(NULL));
        std::vector<std::pair<std::size_t, std::size_t>> diffs;
        diffs.resize(NDIFFS);
        for (auto &[off, dif] : diffs)
        {
            off = static_cast<std::size_t>(rand() % (MSIZE / 8)); // norm to 64-bit addresses
            dif = static_cast<std::size_t>(rand() % 0xFF);
            *((std::size_t *)(v2.data() + off)) ^= dif;
        }
        std::cout << "done." << std::endl;

        std::cout << "run test [" << TESTS[test_cnt] << "] ..." << std::endl;

        std::vector<std::pair<std::size_t, uint64_t>> found_diffs;
        const auto start = std::chrono::steady_clock::now();
        using iter_t = std::vector<uint64_t>::iterator;
        std::pair<iter_t, iter_t> mm_pair{ v1.begin(), v2.begin() };
        while (mm_pair.first != v1.end())
        {
            mm_pair = std::mismatch(mm_pair.first, v1.end(), mm_pair.second, v2.end());

            if (mm_pair.first == v1.end())
            {
                break;
            }
            else
            {
                uint64_t d = *(mm_pair.first) ^ *(mm_pair.second);
                std::size_t dist1 = std::distance(v1.begin(), mm_pair.first);
                std::size_t dist2 = std::distance(v2.begin(), mm_pair.second);
                // std::cout << "dist1[" << dist1 << "]" << " dist2[" << dist2 << "]" << std::endl;
                if (dist1 != dist2)
                    return 2;
                found_diffs.push_back({ dist1, d });

                ++mm_pair.first;
                ++mm_pair.second;
            }
        }

        const auto end = std::chrono::steady_clock::now();
        const std::chrono::duration<double> elapsed_seconds = end - start;
        for (auto &[off, dif] : found_diffs)
            v2[off] ^= dif;

        if (v1 != v2) // byte_diff_cntr != NDIFFS)
        {
            std::cout << "failed!" << std::endl;
            return 1;
        }
        std::cout << "done in [" << elapsed_seconds.count() << " s]" << std::endl;
    }
    ////////////////////////////////////////////////////////////////////////////////////////////////////////

    return 0;
}