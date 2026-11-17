// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file h5_memory_dump.hpp
/// @date 2023-11-09
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_PLUGIN_H5_MEMORY_DUMP_HPP__
#define __COMMON_PLUGIN_H5_MEMORY_DUMP_HPP__

#include "util/h5_helper.hpp"
#include "util/epilogue.hpp"
#include "util/logging.hpp"

template <typename TlmTrace_t>
struct H5_MemoryHash : public util::Epilogue
{
    typedef struct __attribute__((packed, aligned(4))) raw_data_t
    {
        size_t start_;
        size_t end_;
        size_t hash_value_;
    } raw_data_t;

    TlmTrace_t &tlm_;
    int flush(void) override;
    fivp::util::IntervalList<size_t>::segments_t const &segments_;

    fivp::util::H5_DatasetHelper<raw_data_t> h5_handler_;

    H5_MemoryHash(TlmTrace_t &tlm, fivp::util::IntervalList<size_t>::segments_t const &memory_intervals,
                  std::filesystem::path output_path, std::filesystem::path h5_out_file_path,
                  std::filesystem::path h5_group_path);
};

#endif // __COMMON_PLUGIN_H5_MEMORY_DUMP_HPP__
