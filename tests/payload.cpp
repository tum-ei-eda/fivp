// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "multilevel/payload.hpp"
#include <array>
#include <cassert>
#include <iostream>

namespace
{
struct Tag : tlm::tlm_extension<Tag>
{
    int value = 0;
    tlm::tlm_extension_base *clone() const override { return new Tag(*this); }
    void copy_from(const tlm::tlm_extension_base &other) override { value = static_cast<const Tag &>(other).value; }
};

struct Payload
{
    std::array<unsigned char, 8> data{ 1, 2, 3, 4, 5, 6, 7, 8 };
    std::array<unsigned char, 4> enables{ 0xff, 0, 0xff, 0 };
    Tag tag;
    tlm::tlm_generic_payload gp;
    Payload()
    {
        gp.set_address(0x1234567880001000ULL);
        gp.set_command(tlm::TLM_READ_COMMAND);
        gp.set_data_ptr(data.data());
        gp.set_data_length(data.size());
        gp.set_streaming_width(data.size());
        gp.set_byte_enable_ptr(enables.data());
        gp.set_byte_enable_length(enables.size());
        gp.set_extension(&tag);
        gp.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
        gp.set_dmi_allowed(false);
    }
    ~Payload() { gp.clear_extension<Tag>(); }
};

void matching_fields()
{
    Payload completed, request;
    assert(fivp::matching_request(completed.gp, request.gp));
    request.gp.set_address(0x80001000);
    assert(!fivp::matching_request(completed.gp, request.gp));
    request.gp.set_address(completed.gp.get_address());
    request.gp.set_command(tlm::TLM_WRITE_COMMAND);
    assert(!fivp::matching_request(completed.gp, request.gp));
    request.gp.set_command(tlm::TLM_READ_COMMAND);
    request.gp.set_data_length(4);
    assert(!fivp::matching_request(completed.gp, request.gp));
    request.gp.set_data_length(8);
    request.gp.set_streaming_width(4);
    assert(!fivp::matching_request(completed.gp, request.gp));
    request.gp.set_streaming_width(8);
    request.gp.set_byte_enable_length(2);
    assert(!fivp::matching_request(completed.gp, request.gp));
    request.gp.set_byte_enable_length(4);
    request.enables[1] = 0xff;
    assert(!fivp::matching_request(completed.gp, request.gp));
    request.enables[1] = 0;

    // Read buffers are output storage; status, DMI and extensions are not request identity.
    request.data.fill(0xee);
    completed.gp.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
    completed.gp.set_dmi_allowed(true);
    completed.tag.value = 42;
    assert(fivp::matching_request(completed.gp, request.gp));
    completed.gp.set_command(tlm::TLM_WRITE_COMMAND);
    request.gp.set_command(tlm::TLM_WRITE_COMMAND);
    assert(!fivp::matching_request(completed.gp, request.gp));
    request.data = completed.data;
    assert(fivp::matching_request(completed.gp, request.gp));
    request.data[1] ^= 1; // Existing CV32 matching includes disabled lanes too.
    assert(!fivp::matching_request(completed.gp, request.gp));
    request.data = completed.data;

    // Keep the existing one-null-pointer convention; enable lengths still matter.
    request.gp.set_byte_enable_ptr(nullptr);
    assert(fivp::matching_request(completed.gp, request.gp));
    request.gp.set_byte_enable_length(0);
    assert(!fivp::matching_request(completed.gp, request.gp));
    completed.gp.set_byte_enable_length(0);
    assert(fivp::matching_request(completed.gp, request.gp));
    completed.gp.set_byte_enable_ptr(nullptr);
    assert(fivp::matching_request(completed.gp, request.gp));
    request.gp.set_byte_enable_ptr(request.enables.data());
    assert(fivp::matching_request(completed.gp, request.gp));
}

void replay()
{
    Payload completed, request;
    completed.gp.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE);
    completed.gp.set_dmi_allowed(true);
    completed.tag.value = 17;
    request.tag.value = 23;
    request.data.fill(0);
    const auto before_enables = request.enables;
    const auto before_time = sc_core::sc_time_stamp();
    assert(fivp::matching_request(completed.gp, request.gp));
    fivp::copy_response(completed.gp, request.gp);
    assert(request.data == completed.data); // Includes bytes disabled in the request.
    assert(request.gp.get_response_status() == tlm::TLM_COMMAND_ERROR_RESPONSE);
    assert(!request.gp.is_dmi_allowed());
    assert(request.gp.get_extension<Tag>() == &request.tag && request.tag.value == 23);
    assert(request.gp.get_address() == 0x1234567880001000ULL);
    assert(request.gp.get_data_ptr() == request.data.data() && request.gp.get_data_length() == 8);
    assert(request.gp.get_byte_enable_ptr() == request.enables.data() && request.enables == before_enables);
    assert(request.gp.get_byte_enable_length() == 4 && request.gp.get_streaming_width() == 8);
    assert(sc_core::sc_time_stamp() == before_time);

    request.gp.set_command(tlm::TLM_WRITE_COMMAND);
    request.data.fill(0xcc);
    const auto written = request.data;
    completed.gp.set_response_status(tlm::TLM_OK_RESPONSE);
    fivp::copy_response(completed.gp, request.gp);
    assert(request.data == written && request.gp.get_response_status() == tlm::TLM_OK_RESPONSE);

    // Zero-sized payloads do not dereference null storage.
    completed.gp.set_data_length(0);
    request.gp.set_data_length(0);
    completed.gp.set_data_ptr(nullptr);
    request.gp.set_data_ptr(nullptr);
    completed.gp.set_command(tlm::TLM_WRITE_COMMAND);
    assert(fivp::matching_request(completed.gp, request.gp));
    completed.gp.set_command(tlm::TLM_READ_COMMAND);
    request.gp.set_command(tlm::TLM_READ_COMMAND);
    fivp::copy_response(completed.gp, request.gp);
    assert(request.gp.get_response_status() == tlm::TLM_OK_RESPONSE);
}
} // namespace

int sc_main(int, char **)
{
    matching_fields();
    replay();
    std::cout << "Payload request matching and response replay preserve CV32 behavior\n";
    return 0;
}
