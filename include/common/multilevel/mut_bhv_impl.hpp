// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file mut_bhv_impl.hpp
/// @date 2023-09-27
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_MULTILEVEL_MUT_BHV_IMPL_HPP__
#define __COMMON_MULTILEVEL_MUT_BHV_IMPL_HPP__

#include "multilevel/cpu_mux_behavior.hpp"
#include "multilevel/mask_reference.hpp"
#include "multilevel/direct_rtl.hpp"
#include "fivpcore.hpp"
#include "multilevel/fault_injector.hpp"
#include <utility>

#if defined(DHASH_ENABLED)
#if defined(SERIALIZED_DUT_HASH_ENABLED)
#include "transmux_bhv_static_shash_impl.hpp"
#else
#include "transmux_bhv_static_dhash_impl.hpp"
#endif
#else
#include "transmux_bhv_static_impl.hpp"
#endif
#include "transmux_bhv_dynamic_impl.hpp"
// #include "multilevel/fault_injector.hpp"

/* |---------------------------------------| */
/* |  RTL  | CRRTL |  MSK  | DIFF  |  ISS  | */
/* |---------------------------------------| */
/* |  XXX  | [XXX] |       |       |       | only RTL single cpu */
// define FORCE_RTL // -> in fault_injector.hpp!
/* |  XXX  | [XXX] |  XXX  |       |       | simple MASK check   */
// #define DISABLE_ISS_CONVERGE
// #define DISABLE_DIFF_CONVERGE
/* |  XXX  | [XXX] |  XXX  |       |  XXX  | simple MASK check and ISS Check  */
// #define DISABLE_DIFF_CONVERGE
/* |  XXX  | [XXX] |  XXX  |  XXX  |       | DIFF Check  */
// #define DISABLE_ISS_CONVERGE
/* |  XXX  | [XXX] |  XXX  |  XXX  |  XXX  | FULL Check  */

namespace fivp
{

template <typename Wait, typename Cleanup>
void CpuMultiplexerBehavior::run_direct_rtl(Wait &&wait_next_cycle, Cleanup &&after_finish)
{
    detail::run_direct_rtl(
        fivpcore_, fivpcore_.get_fault_injector(), fivpcore_.frontend().get_reference_run_active(),
        std::forward<Wait>(wait_next_cycle), [this](FaultInjectorBase const &fi) { return do_verify_inject_fault(fi); },
        [this, &after_finish]
        {
            prepare_finish_rtl();
            after_finish();
        });
}

template <typename isa_regfile_t>
inline bool compare_isa_registers(isa_regfile_t const &faulty, isa_regfile_t const &ref, size_t reg_addr)
{
    auto faulty_val = faulty.at(reg_addr).read();
    auto reference_val = ref.at(reg_addr).read();
    return faulty_val == reference_val;
}

template <typename vRTLmod_diffAPI_t, bool FORCE_DELTA_CYCLE>
std::vector<vrtlfi::td::UniqueElementTriplet> const &CpuMultiplexerBehavior::generate_runtime_mro(
    vRTLmod_diffAPI_t &diff_api, uint64_t current_clock_cycle)
{
    // make sure that we do not accidentally run this twice in the same cycle
    if (current_clock_cycle != mro_.first)
    {
        mro_.first = current_clock_cycle;
        auto nmb_diff_fields = diff_api.diff_target_dictionaries();
        if (nmb_diff_fields == 0)
        {
            mro_.second.clear(); // delete the old mro contents
        }
        else
        {
            // let sc_signals of diff object settle: -> TODO: best case we use base types of the ports we want to
            // inlcude in diff instead of signal types
            if constexpr (FORCE_DELTA_CYCLE)
            {
                sc_core::wait(SC_ZERO_TIME);
            }
            mro_.second = diff_api.gen_nz_triplet_vec();
        }
    }
    return mro_.second;
}

template <typename vRTLmod_diffAPI_t, bool FORCE_DELTA_CYCLE>
std::vector<vrtlfi::td::UniqueElementTriplet> const &CpuMultiplexerBehavior::generate_runtime_mro_with_system_hash_diff(
    vRTLmod_diffAPI_t &diff_api, uint64_t current_clock_cycle, std::filesystem::path const &cro_dir)
{
    static uint64_t last_cc = 0;
    auto ret = generate_runtime_mro<vRTLmod_diffAPI_t, FORCE_DELTA_CYCLE>(diff_api, current_clock_cycle);

    if (last_cc != current_clock_cycle)
    {
        for (auto &to_append : generate_system_hash_diff_mro(cro_dir, current_clock_cycle))
        {
            mro_.second.push_back(to_append);
        }
    }

    last_cc = current_clock_cycle;
    return mro_.second;
}

template <typename vRTLmod_diffAPI_t>
MRO_Check_result CpuMultiplexerBehavior::fs_try_diff_mask(vRTLmod_diffAPI_t &diff_api_,
                                                          unsigned long long current_clock_cycle,
                                                          // vrtlfi::td::TDentry const *orig_faulty_target,
                                                          size_t orig_faulty_target_id, size_t orig_inj_bit,
                                                          unsigned long long orig_inj_cycle,
                                                          // std::filesystem::path const &mro_fpath,
                                                          // util::Frontend const& frontend,
                                                          bool write_this_mro)
{
    static std::filesystem::path mro_path = get_mro_path();

    if (auto nmb_diff_fields = diff_api_.diff_target_dictionaries())
    {
        auto this_mro = diff_api_.get_non_zeros(); // requires a diff_target_dictionaries() to be run beforehand

        std::filesystem::path mro_dirpath{ mro_path };
        // there are diff fields. So we might do a look up of other experiments or possible add diff objects of our own.

        auto mro__sim_cycle__path = mro_dirpath / std::to_string(current_clock_cycle);
        auto mro__sim_cycle__target__path =
            mro__sim_cycle__path / std::to_string(orig_faulty_target_id); // orig_faulty_target->get_name();
        auto mro__sim_cycle__target__bit__path = mro__sim_cycle__target__path / std::to_string(orig_inj_bit);
        auto mro__sim_cycle__target__bit__inj_cycle__path =
            mro__sim_cycle__target__bit__path / std::to_string(orig_inj_cycle);

        if (__UNLIKELY(std::filesystem::exists(mro__sim_cycle__target__bit__path)))
        {
            for (auto const &dir_entry : std::filesystem::directory_iterator{ mro__sim_cycle__target__bit__path })
            {
                auto lookup_mro = fs_read_mask_reference_object(dir_entry.path());

                if (__UNLIKELY(lookup_mro.empty()))
                {
                    util::logging::LOG_ERROR(
                        "CpuMultiplexerBehavior::try_diff_mask() retrieved MRO triplet list is empty[",
                        dir_entry.path().c_str(), "]");
                    return MRO_Check_result::MRO_CHECK_ERROR;
                }

                if (compare_mros(this_mro, lookup_mro) == 1)
                {
                    util::logging::LOG_INFO(
                        "CpuMultiplexerBehavior::try_diff_mask(): Sim_cycle[", std::to_string(current_clock_cycle),
                        "] lookup diff returned equivalence. Lookup at [", dir_entry.path().c_str(), "]");

                    auto lookup_inj_cycle_str = dir_entry.path().filename().string();
                    size_t lookup_inj_cycle = -1;
                    try
                    {
                        lookup_inj_cycle = boost::lexical_cast<unsigned long long>(lookup_inj_cycle_str);
                    }
                    catch (boost::bad_lexical_cast &e)
                    {
                        util::logging::LOG_ERROR("CpuMultiplexerBehavior::try_diff_mask(): Sim_cycle[",
                                                 std::to_string(current_clock_cycle),
                                                 "] failed to lexical cast to injection cycle of lookup. Lookup at [",
                                                 dir_entry.path().c_str(), "]");
                        return MRO_Check_result::MRO_CHECK_ERROR;
                    }

                    lookup_mro_id_.target_id_ = orig_faulty_target_id; // orig_faulty_target;
                    lookup_mro_id_.inj_bit_ = orig_inj_bit;
                    lookup_mro_id_.inj_cycle_ = lookup_inj_cycle; // here we want the lookup's injection cycle to
                                                                  // stand so we can locate its experiment's data
                    lookup_mro_id_.sim_clock_cycle_ = current_clock_cycle;

                    return MRO_Check_result::MRO_CHECK_LOOKUP_MASK;
                    // break; // found match break loop
                }
            }

            // not found otherwise we would have returned by now. We can make a MRO entry on the tree for this current
            // simulation.
            goto FS_MRO_CHECK_MISMATCH;
        }
        else
        {
        FS_MRO_CHECK_MISMATCH:
            if (write_this_mro)
            {
                util::logging::LOG_DEBUG("CpuMultiplexerBehavior::try_diff_mask(): Sim_cycle[",
                                         std::to_string(current_clock_cycle),
                                         "] lookup diff could not find candidates.\n-> Writing new MRO.");
                if (auto ret = fs_write_mask_reference_object(diff_api_.get_non_zeros(), mro__sim_cycle__path,
                                                              mro__sim_cycle__target__path,
                                                              mro__sim_cycle__target__bit__path, current_clock_cycle))
                {
                    return MRO_Check_result::MRO_CHECK_ERROR;
                }
            }
            return MRO_Check_result::MRO_CHECK_MISMATCH;
        }
    }
    else
    {
        // simulation diff returned equivalence (==0), also no need to create an MRO, because it would be empty.
        util::logging::LOG_DEBUG("CpuMultiplexerBehavior::try_diff_mask(): runtime diff returned equivalence.");
        return MRO_Check_result::MRO_CHECK_SELF_MASK;
    }

    return MRO_Check_result::UNDEF;
}

} // namespace fivp

#endif
