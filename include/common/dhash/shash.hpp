// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file shash.hpp
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_DHASH_SHASH_HPP__
#define __COMMON_DHASH_SHASH_HPP__

#include <boost/functional/hash.hpp>
#include <iostream>

#include "verilated.h"
#include "verilated_save.h"

namespace dhash
{

// this basically is just a VerilatedSave without File I/O
struct HashSerialize : public VerilatedSerialize
{
    // CONSTRUCTORS
    /// Construct new object
    HashSerialize() = default;
    /// Flush, close and destruct
    ~HashSerialize() override {}
    // METHODS
    /// Open the file; call isOpen() to see if errors
    void open(const char *filenamep) VL_MT_UNSAFE_ONE { /* nothing to do here*/ };
    /// Open the file; call isOpen() to see if errors
    void open(const std::string &filename) VL_MT_UNSAFE_ONE { open(filename.c_str()); }
    /// Flush and close the file
    void close() override VL_MT_UNSAFE_ONE { /* nothing to do here*/ };
    /// Flush data to file
    void flush() override VL_MT_UNSAFE_ONE { /* nothing to do here*/ };

    void print_buf(void)
    {
        auto *done = m_bufp;
        while (done != m_cp)
        {
            std::cout << std::hex << (int)(*done);
            ++done;
        }
        std::cout << std::dec << std::endl;
    }

    std::size_t hash(std::size_t seed = 0)
    {
        boost::hash_range(seed, m_bufp, m_cp);
        return seed;
    }
};

} // namespace dhash

#endif // __COMMON_DHASH_SHASH_HPP__