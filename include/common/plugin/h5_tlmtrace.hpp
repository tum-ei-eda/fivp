// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file h5_tlmtrace.hpp
/// @date 2023-09-06
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_PLUGIN_H5_TLMTRACE_HPP__
#define __COMMON_PLUGIN_H5_TLMTRACE_HPP__

#include "tlmtrace.hpp"
#include "util/h5_helper.hpp"
#include "util/epilogue.hpp"

template <size_t N_IN = 1, typename addr_t = uint32_t, typename data_t = uint32_t>
class H5_TlmTrace : public vrtlfi::plugin::TlmTrace<N_IN>, public util::Epilogue
{
    const size_t addr_t_size{ sizeof(addr_t) };
    const size_t data_t_size{ sizeof(data_t) };
    typedef struct __attribute__((packed, aligned(4))) raw_payload_data_t
    {
        uint64_t cc_;
        uint8_t cmd_;
        addr_t addr_;
        data_t data_;
        uint8_t data_len_;
        data_t byte_enable_;
        uint8_t byte_enable_len_;
        uint8_t rsp_;
    } raw_payload_data_t;

    fivp::util::H5_DatasetHelper<raw_payload_data_t> h5_handler_;

  protected:
    inline void log_payload(uint64_t addr_pre_route, const tlm::tlm_generic_payload &gp) override;

  public:
    int flush(void) override /*util::Epilogue::flush()*/;

    H5_TlmTrace(const sc_core::sc_module_name name, pf::ProxyFabric const *pf, const ::pf::util::Config &loadcfg,
                std::filesystem::path output_path, std::filesystem::path h5_out_file_path,
                std::filesystem::path h5_group_path);
    virtual ~H5_TlmTrace(void) = default;
};

#endif // __COMMON_PLUGIN_H5_TLMTRACE_HPP__
