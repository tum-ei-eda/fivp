// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file h5_macro_arch_dump.hpp
/// @date 2023-11-08
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_PLUGIN_H5_MACRO_ARCH_DUMP_HPP__
#define __COMMON_PLUGIN_H5_MACRO_ARCH_DUMP_HPP__

#include "util/h5_helper.hpp"
#include "util/epilogue.hpp"
#include "util/logging.hpp"

template <typename mux_t, typename base_data_t = uint64_t>
struct H5_MacroArchDumper : public util::Epilogue
{
    const size_t base_t_size{ sizeof(base_data_t) };

    mux_t &mux_;
    const bool dump_iss_;
    int flush(void) override;

    typedef struct __attribute__((packed, aligned(4))) raw_data_t
    {
        char type_;
        uint16_t id_;
        base_data_t faulty_val_;
        base_data_t ref_val_;
        base_data_t abstr_val_;
        uint8_t abstr_valid_;
    } raw_data_t;

    fivp::util::H5_DatasetHelper<raw_data_t> h5_handler_;

    H5_MacroArchDumper(mux_t &mux, std::filesystem::path output_path, std::filesystem::path h5_out_file_path,
                       std::filesystem::path h5_group_path, bool dump_iss = true);
};

#endif // __COMMON_PLUGIN_H5_MACRO_ARCH_DUMP_HPP__
