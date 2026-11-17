// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#ifndef FIVP_MULTILEVEL_PAYLOAD_HPP
#define FIVP_MULTILEVEL_PAYLOAD_HPP

#include <tlm>
#include <cstring>

namespace fivp
{

// Compare the reference request against the completed CV32 transaction. Read
// buffers, response status, DMI permission and extensions do not identify a request.
inline bool matching_request(const tlm::tlm_generic_payload &completed, const tlm::tlm_generic_payload &request)
{
    return completed.get_address() == request.get_address() && completed.get_command() == request.get_command() &&
           completed.get_data_length() == request.get_data_length() &&
           completed.get_byte_enable_length() == request.get_byte_enable_length() &&
           completed.get_streaming_width() == request.get_streaming_width() &&
           (!completed.is_write() || completed.get_data_length() == 0 ||
            std::memcmp(request.get_data_ptr(), completed.get_data_ptr(), request.get_data_length()) == 0) &&
           // Preserve CV32's existing convention: compare enables only when both
           // pointers are present, including data bytes from disabled write lanes.
           (!request.get_byte_enable_ptr() || !completed.get_byte_enable_ptr() ||
            request.get_byte_enable_length() == 0 ||
            std::memcmp(request.get_byte_enable_ptr(), completed.get_byte_enable_ptr(),
                        request.get_byte_enable_length()) == 0);
}

// Call after matching_request. Copy response data for reads and status for all
// commands; the request's address, enables, DMI permission and extensions stay intact.
inline void copy_response(const tlm::tlm_generic_payload &completed, tlm::tlm_generic_payload &request)
{
    if (request.is_read() && completed.get_data_length() != 0)
        std::memcpy(request.get_data_ptr(), completed.get_data_ptr(), completed.get_data_length());
    request.set_response_status(completed.get_response_status());
}

} // namespace fivp

#endif
