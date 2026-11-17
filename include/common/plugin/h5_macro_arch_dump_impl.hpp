// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file h5_macro_arch_dump_impl.hpp
/// @date 2023-11-08
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_PLUGIN_H5_MACRO_ARCH_DUMP_IMPL_HPP__
#define __COMMON_PLUGIN_H5_MACRO_ARCH_DUMP_IMPL_HPP__

#include "plugin/h5_macro_arch_dump.hpp"
#include "multilevel/mut_struct_impl.hpp"

template <typename mux_t, typename base_data_t>
H5_MacroArchDumper<mux_t, base_data_t>::H5_MacroArchDumper(mux_t &mux, std::filesystem::path output_path,
                                                           std::filesystem::path h5_out_file_path,
                                                           std::filesystem::path h5_group_path, bool dump_iss)
    : mux_(mux)
    , dump_iss_(dump_iss)
    , h5_handler_(h5_out_file_path, h5_group_path, "march", /*trunc_file=*/false, /*auto_flush=*/false)
{
    auto get_h5_dcode = [](const auto &data)
    {
        switch (sizeof(data))
        {
        case 1:
            return H5::PredType::NATIVE_UINT8;
        case 2:
            return H5::PredType::NATIVE_UINT16;
        case 3:
            [[fallthrough]];
        case 4:
            return H5::PredType::NATIVE_UINT32;
        case 5:
            [[fallthrough]];
        case 6:
            [[fallthrough]];
        case 7:
            [[fallthrough]];
        case 8:
            [[fallthrough]];
        default:
            return H5::PredType::NATIVE_UINT64;
        }
    };

    h5_handler_.init_base_element_type(
        [&](H5::CompType &h5_element_t) -> int
        {
            raw_data_t dummy{};
            h5_element_t.insertMember("type", HOFFSET(raw_data_t, type_), get_h5_dcode(dummy.type_));
            h5_element_t.insertMember("id", HOFFSET(raw_data_t, id_), get_h5_dcode(dummy.id_));
            h5_element_t.insertMember("faulty_val", HOFFSET(raw_data_t, faulty_val_), get_h5_dcode(dummy.faulty_val_));
            h5_element_t.insertMember("ref_val", HOFFSET(raw_data_t, ref_val_), get_h5_dcode(dummy.ref_val_));
            h5_element_t.insertMember("abstr_val", HOFFSET(raw_data_t, abstr_val_), get_h5_dcode(dummy.abstr_val_));
            h5_element_t.insertMember("abstr_valid", HOFFSET(raw_data_t, abstr_valid_), H5::PredType::NATIVE_UINT8);
            return 0;
        });
}

template <typename mux_t, typename base_data_t>
int H5_MacroArchDumper<mux_t, base_data_t>::flush(void)
{
    auto read_iss = [&](raw_data_t &d, auto const &reg)
    {
        // Dormant ISS values are not architectural observations. Some RTL
        // register classes also have no corresponding field in the ISS model.
        if (dump_iss_)
            if (auto field = mux_.get_iss_virtualstruct().findName(reg.get_name()))
            {
                d.abstr_val_ = field->read();
                d.abstr_valid_ = 1;
            }
    };
    auto dump_registers = [&](char type, auto const &faulty, auto const &reference)
    {
        for (auto const &[id, reg] : faulty)
        {
            raw_data_t d{};
            d.type_ = type;
            d.id_ = id;
            d.faulty_val_ = reg.read();
            d.ref_val_ = reference.at(id).read();
            read_iss(d, reg);
            h5_handler_.write(d);
        }
    };
    dump_registers('x', mux_.vrtl_core_.GPR, mux_.vrtl_ref_core_.GPR);
    dump_registers('c', mux_.vrtl_core_.CSR, mux_.vrtl_ref_core_.CSR);
    dump_registers('f', mux_.vrtl_core_.FPR, mux_.vrtl_ref_core_.FPR);
    dump_registers('p', mux_.vrtl_core_.PRIV, mux_.vrtl_ref_core_.PRIV);
    raw_data_t ip{};
    ip.type_ = 'i';
    ip.faulty_val_ = mux_.vrtl_core_.IP.read();
    ip.ref_val_ = mux_.vrtl_ref_core_.IP.read();
    read_iss(ip, mux_.vrtl_core_.IP);
    h5_handler_.write(ip);

    return h5_handler_.flush();
}

#endif // __COMMON_PLUGIN_H5_MACRO_ARCH_DUMP_IMPL_HPP__
