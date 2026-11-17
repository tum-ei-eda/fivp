// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file tlm_transport_chopper.h
/// @date 2020-10-05
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __CVA6_VP_TLM_TRANSPORT_CHOPPER_H__
#define __CVA6_VP_TLM_TRANSPORT_CHOPPER_H__

#include <systemc>
#include "tlm.h"

#define ID_DC "tlm_transport_chopper"

template <size_t IN_WIDTH, size_t OUT_WIDTH, class TARGET, typename target_params_t>
class tlm_transport_chopper : public TARGET
{

  public:
    tlm_transport_chopper(sc_core::sc_module_name name, target_params_t &&params)
        : TARGET(name, std::move(params))
    {
        // reset();
        if (IN_WIDTH % OUT_WIDTH)
        {
            SC_REPORT_FATAL(ID_DC, "DcPeriphTransactor IN/OUT not a multiplicity of each other");
        }
    }

    virtual ~tlm_transport_chopper(void) = default;

    void b_transport(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay)
    {

        auto addr = gp.get_address();
        auto ptr = gp.get_data_ptr();
        auto cmd = gp.get_command();
        auto len = gp.get_data_length();
        auto be = gp.get_byte_enable_ptr();
        auto be_len = gp.get_byte_enable_length();

        size_t n_chunks = (IN_WIDTH >= OUT_WIDTH) ? IN_WIDTH / OUT_WIDTH : OUT_WIDTH / IN_WIDTH;
        gp.set_data_length(OUT_WIDTH / 8);
        if (be)
        {
            gp.set_byte_enable_length(OUT_WIDTH / 8);
        }
        for (size_t ch_i = 0; ch_i < n_chunks; ++ch_i)
        {
            bool transmit = false;
            if (be)
            {
                for (int byte_i = 0; byte_i < OUT_WIDTH / 8; ++byte_i)
                {
                    if (be[ch_i * OUT_WIDTH / 8 + byte_i] != 0)
                    {
                        transmit = true;
                        break;
                    }
                }
            }
            else
            {
                transmit = true;
            }
            if (transmit)
            {
                gp.set_address(addr + ch_i * OUT_WIDTH / 8);
                gp.set_data_ptr(gp.get_data_ptr() + ch_i * OUT_WIDTH / 8);
                gp.set_byte_enable_ptr(gp.get_byte_enable_ptr() + ch_i * OUT_WIDTH / 8);

                TARGET::b_transport(gp, delay);

                if (gp.get_response_status() != tlm::TLM_OK_RESPONSE)
                    break;
            }
        }
        // restore pointer metrics
        gp.set_data_length(len);
        gp.set_data_ptr(ptr);
        gp.set_byte_enable_ptr(be);
        gp.set_byte_enable_length(be_len);
    }

    virtual void b_transport(int id, tlm::tlm_generic_payload &gp, sc_core::sc_time &t)
    {

        auto addr = gp.get_address();
        auto ptr = gp.get_data_ptr();
        auto cmd = gp.get_command();
        auto len = gp.get_data_length();
        auto be = gp.get_byte_enable_ptr();
        auto be_len = gp.get_byte_enable_length();
        auto slen = gp.get_streaming_width();

        size_t n_chunks = (IN_WIDTH >= OUT_WIDTH) ? IN_WIDTH / OUT_WIDTH : OUT_WIDTH / IN_WIDTH;
        gp.set_data_length(OUT_WIDTH / 8);
        gp.set_streaming_width(OUT_WIDTH / 8);
        if (be)
        {
            gp.set_byte_enable_length(OUT_WIDTH / 8);
        }
        for (size_t ch_i = 0; ch_i < n_chunks; ++ch_i)
        {
            bool transmit = false;
            if (be)
            {
                for (int byte_i = 0; byte_i < OUT_WIDTH / 8; ++byte_i)
                {
                    if (be[ch_i * OUT_WIDTH / 8 + byte_i] != 0)
                    {
                        transmit = true;
                        break;
                    }
                }
            }
            else
            {
                transmit = true;
            }
            if (transmit)
            {
                gp.set_address(addr + ch_i * OUT_WIDTH / 8);
                gp.set_data_ptr(gp.get_data_ptr() + ch_i * OUT_WIDTH / 8);
                // gp.set_byte_enable_ptr(gp.get_byte_enable_ptr() + ch_i * OUT_WIDTH/8);
                gp.set_byte_enable_ptr(nullptr);
                TARGET::b_transport(id, gp, t);

                if (gp.get_response_status() != tlm::TLM_OK_RESPONSE)
                    break;
            }
        }
        // restore pointer metrics
        gp.set_streaming_width(slen);
        gp.set_data_length(len);
        gp.set_data_ptr(ptr);
        gp.set_byte_enable_ptr(be);
        gp.set_byte_enable_length(be_len);
    }
};

#endif /* __CVA6_VP_TLM_TRANSPORT_CHOPPER_H__ */
