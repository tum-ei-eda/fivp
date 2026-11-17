// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file h5_dhash.hpp
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_DHASH_H5_DHASH_HPP__
#define __COMMON_DHASH_H5_DHASH_HPP__

#include "dhash/dhash.hpp"
#include "util/h5_helper.hpp"
#include <filesystem>

namespace dhash
{

struct H5_DhashCache : public DhashCache
{
    typedef Request::raw_payload_data_t raw_data_t;
    int flush(DhashCache const &cache);
    int restore(DhashCache &cache);

    fivp::util::H5_DatasetHelper<raw_data_t> h5_handler_;

    H5_DhashCache(std::filesystem::path h5_out_file_path);
    virtual ~H5_DhashCache(void){};
};

} // namespace dhash

#endif // __COMMON_DHASH_H5_DHASH_HPP__