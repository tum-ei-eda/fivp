// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file h5_tlmtrace_impl.hpp
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_PLUGIN_H5_TLMTRACE_IMPL__
#define __COMMON_PLUGIN_H5_TLMTRACE_IMPL__

#include "plugin/h5_tlmtrace.hpp"
#include "util/h5_helper.hpp"
#include "util/epilogue.hpp"

template <size_t N_IN, typename addr_t, typename data_t>
int H5_TlmTrace<N_IN, addr_t, data_t>::flush(void)
{
    vrtlfi::plugin::TlmTrace<N_IN>::final(0); // let tlmtrace dump segments before last flush
    return h5_handler_.flush();
}

template <size_t N_IN, typename addr_t, typename data_t>
void H5_TlmTrace<N_IN, addr_t, data_t>::log_payload(uint64_t addr_pre_route, const tlm::tlm_generic_payload &gp)
{
    static raw_payload_data_t _storage{};

    auto ptr = gp.get_data_ptr();
    auto cmd = gp.get_command();
    auto len = gp.get_data_length();
    auto be = gp.get_byte_enable_ptr();
    auto be_len = gp.get_byte_enable_length();
    auto resp = gp.get_response_status();
    addr_t addr = static_cast<addr_t>(addr_pre_route);
    // data_t data = 0, byte_enable = 0;

    _storage.cc_ = vrtlfi::plugin::TlmTrace<N_IN>::pf_->get_time();
    _storage.cmd_ = gp.get_command();
    _storage.rsp_ = resp;
    for (int i = 0; i < (len / data_t_size + ((len % data_t_size) != 0)); ++i)
    {
        auto length = (i < len / data_t_size) ? data_t_size : len % data_t_size;

        _storage.addr_ = static_cast<addr_t>(addr_pre_route) + i * data_t_size;
        _storage.data_len_ = length;

        _storage.data_ = 0;
        _storage.byte_enable_ = 0;
        std::memcpy(&(_storage.data_), &(ptr[i * data_t_size]), length);
        if (be != nullptr && be_len != 0)
        {
            // TLM repeats the byte-enable pattern across the payload. A burst may
            // have more enables than fit in one trace record.
            auto *enabled = reinterpret_cast<unsigned char *>(&_storage.byte_enable_);
            for (size_t j = 0; j < length; ++j)
                enabled[j] = be[(i * data_t_size + j) % be_len];
            _storage.byte_enable_len_ = length;
        }
        else
        {
            _storage.byte_enable_len_ = 0;
            _storage.byte_enable_ = 0;
        }
        //_storage.byte_enable_ = byte_enable;
        //_storage.data_ = data;

        h5_handler_.write(_storage);
    }
}

template <size_t N_IN, typename addr_t, typename data_t>
H5_TlmTrace<N_IN, addr_t, data_t>::H5_TlmTrace(const sc_core::sc_module_name name, pf::ProxyFabric const *pf,
                                               const ::pf::util::Config &loadcfg, std::filesystem::path output_path,
                                               std::filesystem::path h5_out_file_path,
                                               std::filesystem::path h5_group_path)
    : vrtlfi::plugin::TlmTrace<N_IN>(name, pf, loadcfg, output_path)
    , h5_handler_(h5_out_file_path, h5_group_path, "tlm", /*trunc_file=*/false, /*auto_flush=*/false)
{
    h5_handler_.init_base_element_type(
        [&](H5::CompType &h5_element_t) -> int
        {
            h5_element_t.insertMember("clock_cycle", HOFFSET(raw_payload_data_t, cc_), H5::PredType::NATIVE_UINT64);
            h5_element_t.insertMember("command", HOFFSET(raw_payload_data_t, cmd_), H5::PredType::NATIVE_UINT8);
            switch (addr_t_size)
            {
            case 1:
                h5_element_t.insertMember("address", HOFFSET(raw_payload_data_t, addr_), H5::PredType::NATIVE_UINT8);
                break;
            case 2:
                h5_element_t.insertMember("address", HOFFSET(raw_payload_data_t, addr_), H5::PredType::NATIVE_UINT16);
                break;
            case 3:
                [[fallthrough]];
            case 4:
                h5_element_t.insertMember("address", HOFFSET(raw_payload_data_t, addr_), H5::PredType::NATIVE_UINT32);
                break;
            case 5:
                [[fallthrough]];
            case 6:
                [[fallthrough]];
            case 7:
                [[fallthrough]];
            case 8:
                h5_element_t.insertMember("address", HOFFSET(raw_payload_data_t, addr_), H5::PredType::NATIVE_UINT64);
                break;
            default:
                fivp::util::logging::LOG_ERROR("H5_*:: Failed to initialize TLM payload compound!");
                return -1;
            }
            switch (data_t_size)
            {
            case 1:
                h5_element_t.insertMember("data", HOFFSET(raw_payload_data_t, data_), H5::PredType::NATIVE_UINT8);
                h5_element_t.insertMember("byte_enable", HOFFSET(raw_payload_data_t, byte_enable_),
                                          H5::PredType::NATIVE_UINT8);
                break;
            case 2:
                h5_element_t.insertMember("data", HOFFSET(raw_payload_data_t, data_), H5::PredType::NATIVE_UINT16);
                h5_element_t.insertMember("byte_enable", HOFFSET(raw_payload_data_t, byte_enable_),
                                          H5::PredType::NATIVE_UINT16);
                break;
            case 3:
                [[fallthrough]];
            case 4:
                h5_element_t.insertMember("data", HOFFSET(raw_payload_data_t, data_), H5::PredType::NATIVE_UINT32);
                h5_element_t.insertMember("byte_enable", HOFFSET(raw_payload_data_t, byte_enable_),
                                          H5::PredType::NATIVE_UINT32);
                break;
            case 5:
                [[fallthrough]];
            case 6:
                [[fallthrough]];
            case 7:
                [[fallthrough]];
            case 8:
                h5_element_t.insertMember("data", HOFFSET(raw_payload_data_t, data_), H5::PredType::NATIVE_UINT64);
                h5_element_t.insertMember("byte_enable", HOFFSET(raw_payload_data_t, byte_enable_),
                                          H5::PredType::NATIVE_UINT64);
                break;
            default:
                fivp::util::logging::LOG_ERROR("H5_*:: Failed to initialize TLM payload compound!");
                return -1;
            }
            h5_element_t.insertMember("data_length", HOFFSET(raw_payload_data_t, data_len_),
                                      H5::PredType::NATIVE_UINT8);
            h5_element_t.insertMember("byte_enable_len", HOFFSET(raw_payload_data_t, byte_enable_len_),
                                      H5::PredType::NATIVE_UINT8);
            h5_element_t.insertMember("response", HOFFSET(raw_payload_data_t, rsp_), H5::PredType::NATIVE_UINT8);
            return 0;
        });
}

#endif // __COMMON_PLUGIN_H5_TLMTRACE_IMPL__
