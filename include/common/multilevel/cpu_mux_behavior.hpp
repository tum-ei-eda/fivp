// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cpu_mux_behavior.hpp
/// @date 2023-04-03
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_MULTILEVEL_CPU_MUX_BEHAVIOR_HPP__
#define __COMMON_MULTILEVEL_CPU_MUX_BEHAVIOR_HPP__

#include <memory>
#include <iostream>
#include <fstream>
#include <filesystem>

#include <systemc>
using namespace sc_core;
using namespace sc_dt;

#include "tlm_core/tlm_2/tlm_generic_payload/tlm_gp.h"
#include "multilevel/switch_system.hpp"
#include "etiss-sc/tlm/generic/cpu_base.h"
#include "util/types.hpp"
#include "util/logging.hpp"

#include "targetdictionary.hpp"

#include "multilevel/mask_reference.hpp"

#if defined(SYS_DIFF)
#include "diff/diff_io.hpp"
#endif

#if defined(DHASH_ENABLED)
#include "dhash/dhash.hpp"
#endif

namespace fivp
{
class CPUStructBase;
class FIVPCore;
class FaultInjectorBase;

typedef etiss_sc::CPUParams CpuMuxParams;

/// \brief Mask Reference Object Identifier class
typedef struct MRO_Id
{
    uint16_t target_id_{ static_cast<uint16_t>(-1) };
    uint16_t inj_bit_{ static_cast<uint16_t>(-1) };
    uint64_t inj_cycle_{ static_cast<uint64_t>(-1) };
    uint64_t sim_clock_cycle_{ static_cast<uint64_t>(-1) };
} mro_id_t; ///< This variable will be set in case try_diff_mask finds an equivalent experiment

/// \brief Dhash  Reference Object Identifier class
typedef struct Dhash_Id
{
    // std::size_t sim_exp{ static_cast<std::size_t>(-1) };
    std::size_t match_exp_id{ static_cast<std::size_t>(-1) };
    std::size_t match_exp_cycle{ static_cast<std::size_t>(-1) };
    std::size_t sim_cycle{ static_cast<std::size_t>(-1) };
} dhash_id_t;

class CpuMultiplexerBehavior
{
  protected:
    enum SwitchStatus
    {
        fast_forward_checkpoint, // nothing really only forwarding time to mimick checkpoint timestamp
        fast_forward_iss,        // only iss
        switch_down_pending,
        switching_down,
        test_active,
        rtl_ref_active,
        switch_up_pending,
        switching_up,
        converge_iss,
        converge_rtl,
        converge_ref
    } switch_status_{ SwitchStatus::fast_forward_iss };

    fivp::FIVPCore const &fivpcore_;

    // Run from the backend's direct-RTL thread after enabling both RTL cores.
    // wait_next_cycle preserves synchronized cancellation; after_finish runs
    // after prepare_finish_rtl() and before publishing successful completion.
    template <typename Wait, typename Cleanup>
    void run_direct_rtl(Wait &&wait_next_cycle, Cleanup &&after_finish);

    bool fault_active_{ false };
    // sc_core::sc_event start_switching_to_vrtl_sim_{ "start_switching_to_vrtl_sim_event" };
    bool iss_cpu_paused_on_switch_{ false };
    bool is_second_vrtl_gp_in_switch_mode_{ false };
    bool systeminterface_faulty_and_reference_aligned_{ true };
#ifdef DO_COMPARE_V2
    std::map<size_t, std::string> MACRO_regs_map_;
#endif

#if defined(SYS_DIFF)
    std::unique_ptr<Diff_IO_Handler_Base> context_rtl_diff_h_{ nullptr };
    std::unique_ptr<Diff_IO_Handler_Base> context_sys_diff_h_{ nullptr };
#endif
    std::unique_ptr<MaskReferenceObject_Handler_Base> context_mro_h_{ nullptr };
    std::unique_ptr<MaskReferenceObject_Handler_Base> lookup_mro_h_{ nullptr };
    std::map<std::string, std::vector<uint64_t>> available_injcycles_cash_{};
    std::filesystem::path const &get_mro_path(void) const;
    std::pair<uint64_t, std::vector<vrtlfi::td::UniqueElementTriplet>> mro_{};

  public:
    virtual std::list<std::string> const &get_isa_regs(void) const = 0;

    std::vector<uint64_t> const &get_injection_cycles(size_t target_id, size_t inj_bit);
    MRO_Check_result check_mro(unsigned long long current_clock_cycle, size_t orig_faulty_target_id,
                               size_t orig_injection_bit, unsigned long long orig_injection_cycle);
    int write_mro(uint64_t current_clock_cycle, size_t orig_faulty_target_id, size_t orig_injection_bit,
                  size_t orig_injection_cycle);
#if defined(SYS_DIFF)
    int write_diff(uint64_t current_clock_cycle, size_t orig_faulty_target_id, size_t orig_injection_bit,
                   size_t orig_injection_cycle, std::size_t rtl_dhash, std::size_t sys_dhash,
                   std::vector<vrtlfi::td::UniqueElementTriplet> const &rtl_diff,
                   std::vector<vrtlfi::td::UniqueElementTriplet> const &sys_diff);
#endif

    mro_id_t lookup_mro_id_;

    // RTL-only backends may drive the shared lifecycle without executing ETISS.
    virtual void register_switch_system(std::shared_ptr<SwitchSystemAddressCallback>) {}

    virtual void forward_clk() = 0;
    virtual void forward_rst() = 0;
    virtual void handle_boot() {}; /// not needed for all types of Mux

    virtual MuxEvent_type do_switch_down(void) { return MuxEvent_type::NONE; } /// not needed for all types of Mux
    virtual MuxEvent_type do_switch_down_checkpoint(uid_entry_t switch_uid)
    {
        return MuxEvent_type::NONE;
    } /// not needed for all Mux types
    virtual MuxEvent_type do_construct_cros(std::list<unsigned long> const &cro_ids)
    {
        return MuxEvent_type::NONE;
    } /// not needed for all types of Mux
    virtual MuxEvent_type do_warm_up_issforward(FaultInjectorBase const &fi); /// not needed for all Mux types
    virtual MuxEvent_type do_warm_up_checkpoint(uid_entry_t switch_uid, uid_entry_t fault_uid,
                                                FaultInjectorBase const &fi);  /// not needed for all Mux types
    virtual MuxEvent_type do_verify_inject_fault(FaultInjectorBase const &fi); /// not needed for all Mux types

    template <typename vRTLmod_diffAPI_t, typename fault_injector_ptr_t>
    MuxEvent_type do_dynamic_cooldown(fault_injector_ptr_t fi);

    template <typename vRTLmod_diffAPI_t, typename fault_injector_ptr_t>
    MuxEvent_type do_static_cooldown(fault_injector_ptr_t fi);
#ifdef DO_COMPARE_V2
    virtual void advance_simulation(void) = 0;          ///< e.g. wait for clock neg edge
    virtual void advance_simulation_pos_edge(void) = 0; ///< e.g. wait for clock pos edge
#else
#endif
    virtual MuxEvent_type do_test_converge(void) { return MuxEvent_type::UNDEF; } /// not needed for all Mux types

    virtual MuxEvent_type do_checkpoint_restore_object_maskcheck_converge(void)
    {
        return MuxEvent_type::UNDEF;
    } /// not needed for all Mux types
    virtual int do_restore_refcore_from_checkpoint(std::filesystem::path const &cro_dir)
    {
        return -1;
    } /// not needed for all Mux types
    virtual int memcmp_sim_vs_checkpoint(std::filesystem::path const &cro_dir) const
    {
        return -1;
    } /// not needed for all Mux types
    virtual std::vector<vrtlfi::td::UniqueElementTriplet> generate_system_hashes(void) const { return {}; }
    std::vector<vrtlfi::td::UniqueElementTriplet> generate_system_hash_diff_mro(std::filesystem::path const &cro_dir,
                                                                                uint64_t current_clock_cycle) const;

    virtual MuxEvent_type prepare_finish_iss(void) { return MuxEvent_type::UNDEF; } /// not needed for all Mux types

    virtual void prepare_finish_rtl(void)
    {
        switch_status_ = SwitchStatus::converge_rtl;
    } /// not needed for all Mux types
    virtual void prepare_finish_ref(void)
    {
        switch_status_ = SwitchStatus::converge_ref;
    } /// not needed for all Mux types
    virtual void prepare_finish_mask_ref(void); /// not needed for all Mux types
#if defined(DHASH_ENABLED)
    virtual void prepare_finish_dhash_hit(void); /// not needed for all Mux types
    dhash::Request dhash_hit_request_;
    dhash::Response dhash_hit_response_;
#if defined(DYNAMIC_SYSHASH_ENABLED)
  protected:
    std::size_t dyn_syshash_{ 0 }; ///< this is a dynamically growing hash. It's current hash value should be combined
                                   ///< with each new transaction hash that alters the non-RTL simulation state (SYS)
  public:
    void syshash_combine_transaction(tlm::tlm_generic_payload const &gp);
#endif // defined(DYNAMIC_SYSHASH_ENABLED)
#endif // defined(DHASH_ENABLED)

#if defined(SYS_DIFF)
    // uint32_t def_lo_{-1};
    // uint32_t def_hi_{0};
    std::set<uint64_t> def_addrs_{};
    // std::list<uint32_t> def_addrs_{}; ///< this holds all def addresses used by the initiator, should be sorted and
    ///< uniquified sporadically
    virtual std::vector<vrtlfi::td::UniqueElementTriplet> generate_system_diff(
        std::filesystem::path const &cro_dir) = 0;
    void trace_def_address(tlm::tlm_generic_payload const &gp);
#endif

    template <typename vRTLmod_diffAPI_t, bool FORCE_DELTA_CYCLE = true>
    std::vector<vrtlfi::td::UniqueElementTriplet> const &generate_runtime_mro(vRTLmod_diffAPI_t &diff_api,
                                                                              uint64_t current_clock_cycle);

    template <typename vRTLmod_diffAPI_t, bool FORCE_DELTA_CYCLE = true>
    std::vector<vrtlfi::td::UniqueElementTriplet> const &generate_runtime_mro_with_system_hash_diff(
        vRTLmod_diffAPI_t &diff_api, uint64_t current_clock_cycle, std::filesystem::path const &cro_dir);

    template <typename vRTLmod_diffAPI_t>
    MRO_Check_result fs_try_diff_mask(vRTLmod_diffAPI_t &diff_api_, unsigned long long current_clock_cycle,
                                      size_t orig_faulty_target_id, size_t orig_inj_bit,
                                      unsigned long long orig_inj_cycle,
                                      // std::filesystem::path const &mro_fpath,
                                      // util::Frontend const& frontend,
                                      bool write_this_mro);

    CpuMultiplexerBehavior(fivp::FIVPCore const &fivpcore)
        : fivpcore_(fivpcore)
    {
    }

    virtual ~CpuMultiplexerBehavior(void) = default;

    /************************************************************************
     * logging                                                              *
     ************************************************************************/
    virtual void console_log(tlm::tlm_generic_payload &gp, const char *name) const;
    virtual void log_gp(tlm::tlm_generic_payload &gp) const;
    virtual void log_core_flags(CPUStructBase const *vrtl_core) const = 0;
};

} // namespace fivp

#endif // __COMMON_MULTILEVEL_CPU_MUX_BEHAVIOR_HPP__
