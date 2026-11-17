// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file h5_memory_arch_dump_impl.hpp
/// @date 2023-11-09
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_PLUGIN_H5_MEMORY_DUMP_IMPL__
#define __COMMON_PLUGIN_H5_MEMORY_DUMP_IMPL__

#include "plugin/h5_memory_dump.hpp"
#include <boost/functional/hash.hpp>
#include <array>
#include <algorithm>
#include "plugin/tlmtrace.hpp"
#include "tlm_utils/simple_initiator_socket.h"

template <typename TlmTrace_t>
H5_MemoryHash<TlmTrace_t>::H5_MemoryHash(TlmTrace_t &tlm,
                                         fivp::util::IntervalList<size_t>::segments_t const &memory_intervals,
                                         std::filesystem::path output_path, std::filesystem::path h5_out_file_path,
                                         std::filesystem::path h5_group_path)
    : tlm_(tlm)
    , segments_(memory_intervals)
    , h5_handler_(h5_out_file_path, h5_group_path, "mem_hash", /*trunc_file=*/false, /*auto_flush=*/false)
{
    h5_handler_.init_base_element_type(
        [&](H5::CompType &h5_element_t) -> int
        {
            raw_data_t dummy{};
            h5_element_t.insertMember("start", HOFFSET(raw_data_t, start_), H5::PredType::NATIVE_UINT64);
            h5_element_t.insertMember("end", HOFFSET(raw_data_t, end_), H5::PredType::NATIVE_UINT64);
            h5_element_t.insertMember("hash", HOFFSET(raw_data_t, hash_value_), H5::PredType::NATIVE_UINT64);
            return 0;
        });
}

template <typename TlmTrace_t>
int H5_MemoryHash<TlmTrace_t>::flush(void)
{
    // Debug reads preserve the bus address mapping without granting execution
    // DMI that would bypass configured TLM termination. Intervals are inclusive.
    std::array<uint8_t, 4096> data{};
    for (const auto &interval : segments_)
    {
        size_t address = interval.start_;
        size_t hash = 0;
        while (true)
        {
            const size_t remaining_after_first = interval.end_ - address;
            const unsigned count = remaining_after_first >= data.size()
                                       ? static_cast<unsigned>(data.size())
                                       : static_cast<unsigned>(remaining_after_first) + 1;
            tlm::tlm_generic_payload gp{};
            gp.set_command(tlm::TLM_READ_COMMAND);
            gp.set_address(address);
            gp.set_data_ptr(data.data());
            gp.set_data_length(count);
            gp.set_streaming_width(count);
            gp.set_byte_enable_ptr(nullptr);
            gp.set_byte_enable_length(0);
            gp.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
            const unsigned transferred = tlm_.transport_dbg(gp);
            if (transferred != count)
            {
                fivp::util::logging::LOG_ERROR("H5_MemoryHash incomplete debug read at ", std::to_string(address), ": ",
                                               std::to_string(transferred), "/", std::to_string(count));
                return -1;
            }
            // hash_range has byte-buffer specializations whose seeded result
            // depends on chunk boundaries in newer Boost releases.
            for (unsigned i = 0; i < count; ++i)
                boost::hash_combine(hash, data[i]);
            if (remaining_after_first < count)
                break; // Includes the final byte without overflowing an end address of SIZE_MAX.
            address += count;
        }
        raw_data_t d{ interval.start_, interval.end_, hash };
        if (h5_handler_.write(d) != 0)
            return -1;
    }

    return h5_handler_.flush();
}

#endif // __COMMON_PLUGIN_H5_MEMORY_DUMP_IMPL__
