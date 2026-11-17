// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

#include "dhash/h5_dhash.hpp"
#include "dhash/dhash.hpp"

namespace dhash
{

H5_DhashCache::H5_DhashCache(std::filesystem::path h5_out_file_path)
    : h5_handler_(h5_out_file_path, "G", "dhash_cache", /*trunc_file=*/false, /*auto_flush=*/false)
{
    h5_handler_.init_base_element_type(
        [&](H5::CompType &h5_element_t) -> int
        {
            raw_data_t dummy{};
            h5_element_t.insertMember("sys_hash", HOFFSET(raw_data_t, sim_sys_hash_), H5::PredType::NATIVE_UINT64);
            h5_element_t.insertMember("vrtl_hash", HOFFSET(raw_data_t, sim_vrtl_hash_), H5::PredType::NATIVE_UINT64);
            h5_element_t.insertMember("sim_cycle", HOFFSET(raw_data_t, sim_current_cycle_),
                                      H5::PredType::NATIVE_UINT64);
            h5_element_t.insertMember("exp_nmb", HOFFSET(raw_data_t, sim_exp_nmb_), H5::PredType::NATIVE_UINT64);
            return 0;
        });
}

int H5_DhashCache::flush(DhashCache const &workload)
{
    DhashCache::cache_t const &cache = workload.cache_;
    for (auto const &[sys_hash, inner_map] : cache)
    {
        for (auto const &[vrtl_hash, payload] : inner_map)
        {
            raw_data_t d{ sys_hash, vrtl_hash, payload.match_sim_cycle_, payload.match_exp_nmb_ };
            LOG_DEBUG("[H5_DashCache] writing: {", std::to_string(sys_hash), ", ", std::to_string(vrtl_hash), ", ",
                      std::to_string(payload.match_sim_cycle_), ", ", std::to_string(payload.match_exp_nmb_), "}");
            h5_handler_.write(d);
        }
    }

    return h5_handler_.flush();
}

int H5_DhashCache::restore(DhashCache &workload)
{
    auto shape = h5_handler_.get_shape();

    if (shape.size() != 1)
        return 1;

    for (const auto &x : h5_handler_.read_multiple(0, shape[0]))
    {
        Response rsp = workload.check_update<true>(x);
    }

    return 0;
}

} // namespace dhash
