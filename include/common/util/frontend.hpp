// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file frontend.hpp
/// @date 2021-02-21
/// @brief VRTL fault injection command line interface
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __VRTLFI_UTIL_FRONTEND_HPP__
#define __VRTLFI_UTIL_FRONTEND_HPP__

#include <boost/program_options.hpp>
#include <filesystem>
#include <stdint.h>
#include "util/types.hpp"
#include "util/utility.hpp"

#include "etiss-sc/utils/config.h"
#include "etiss/ETISS.h"

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for all fivp
namespace fivp
{

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for utility stuff
namespace util
{

class Frontend
{
  private:
    // std::filesystem::path temp_directory_path_;
    // std::filesystem::path temp_config_file_path_;

    SimulationLevel_type simulation_mode_{ SimulationLevel_type::UNDEF };
    Boot_type boot_type_{ Boot_type::UNDEF };
    Converge_type converge_type_{ Converge_type::UNDEF };
    MaskReferenceObject_type mro_type_{ MaskReferenceObject_type::UNDEF };
    Output_type out_type_{ Output_type::UNDEF };

    struct
    {
        std::filesystem::path etiss_cfg_fpath_;
        std::filesystem::path vp_cfg_fpath_;
        std::filesystem::path fi_cfg_fpath_;
        std::filesystem::path log_fpath_;
        std::filesystem::path pfplugins_cfg_fpath_;
        SimulationMode simulation_start_mode_;
        unsigned long long switch_cycle_;
        std::filesystem::path output_directory_path_;

        std::string simulation_mode_;
        std::string boot_type_;
        std::string converge_type_;
        std::filesystem::path cro_fpath_;
        std::filesystem::path sro_fpath_;
        std::filesystem::path mro_fpath_;
        bool reference_run_active_;
        unsigned long checkpoint_interval_;
        unsigned long checkpoint_segment_;
        unsigned long start_checkpoint_;
        unsigned long end_checkpoint_;

        bool force_converge_rtl_;
        bool dump_macro_arch_;
        std::string dump_memory_intervals_;

        std::filesystem::path h5_out_fpath_;
        std::filesystem::path h5_out_gpath_;

        unsigned long experiment_uid_;
        std::string dhash_host_address_;
        unsigned long dhash_host_port_;
    } options_{};

    mutable std::unique_ptr<etiss::Initializer> etiss_init_;

  public:
    etiss::Initializer *get_etiss_init(void) const { return etiss_init_.get(); }

    // SimulationMode get_sim_mode(void) const { return options_.simulation_start_mode_; }
    int get_switch_cycle(void) const { return options_.switch_cycle_; }
    void set_switch_cycle(unsigned long long switch_cycle) { options_.switch_cycle_ = switch_cycle; }
    std::filesystem::path const &get_output_directory(void) const { return options_.output_directory_path_; }
    std::string get_etiss_config_path(void) const { return std::string("-i") + options_.etiss_cfg_fpath_.string(); }
    std::string get_vp_config_path(void) const { return options_.vp_cfg_fpath_.string(); }
    std::string get_fi_config_path(void) const { return options_.fi_cfg_fpath_.string(); }
    std::string get_pf_plugins_config_path(void) const { return options_.pfplugins_cfg_fpath_.string(); }
    std::filesystem::path const &get_log_file_path(void) const { return options_.log_fpath_; }
    bool get_reference_run_active(void) const { return options_.reference_run_active_; }
    std::filesystem::path const &get_cro_path(void) const { return options_.cro_fpath_; }
    std::filesystem::path const &get_sro_path(void) const { return options_.sro_fpath_; }
    std::filesystem::path const &get_mro_path(void) const { return options_.mro_fpath_; }
    unsigned long get_checkpoint_segment(void) const { return options_.checkpoint_segment_; }
    unsigned long get_checkpoint_interval(void) const { return options_.checkpoint_interval_; }
    unsigned long get_start_checkpoint(void) const { return options_.start_checkpoint_; }
    unsigned long get_end_checkpoint(void) const { return options_.end_checkpoint_; }
    unsigned long get_experiment_uid(void) const { return options_.experiment_uid_; }
    std::string const &get_dhash_host_address(void) const { return options_.dhash_host_address_; }
    unsigned long get_dhash_host_port(void) const { return options_.dhash_host_port_; }

    bool full_checkpoint_interval(void) const
    {
        return (options_.end_checkpoint_ == 0) && (options_.start_checkpoint_ == 0);
    }

    SimulationLevel_type const &get_simulation_mode(void) const { return simulation_mode_; }
    Boot_type const &get_boot_mode(void) const { return boot_type_; }
    Converge_type const &get_converge_mode(void) const { return converge_type_; }
    MaskReferenceObject_type get_mro_type(void) const { return mro_type_; }
    Output_type get_out_type(void) const { return out_type_; }

    bool get_force_converge_rtl(void) const { return options_.force_converge_rtl_; }
    bool get_eos_macro_arch_dump(void) const { return options_.dump_macro_arch_; }
    IntervalList<size_t>::segments_t const *get_eos_memory_dumps(void) const
    {
        static IntervalList<size_t> x{ options_.dump_memory_intervals_ };
        return x.segs_.empty() ? nullptr : &(x.segs_);
    }

    std::filesystem::path const &get_h5_out_file(void) const { return options_.h5_out_fpath_; }
    std::filesystem::path const &get_h5_out_group(void) const { return options_.h5_out_gpath_; }

    template <typename argvT, typename... lisT>
    int init(int argc, argvT **argv, lisT... args_append);

    virtual int init(std::vector<std::string> &args);

    Frontend(void);
    template <typename argvT, typename... lisT>
    Frontend(int argc, argvT **argv, lisT... args_append);
    Frontend(std::vector<std::string> &args);
    virtual ~Frontend(void) = default;
};

template <typename argvT, typename... lisT>
Frontend::Frontend(int argc, argvT **argv, lisT... args_append)
    : Frontend()
{
    init(argc, argv);
}

template <typename argvT, typename... lisT>
int Frontend::init(int argc, argvT **argv, lisT... args_append)
{
    static_assert(std::is_same<const char, argvT>::value || std::is_same<char, argvT>::value,
                  "argv must be of type const char or char");

    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i)
    {
        args.push_back(std::string(argv[i]));
    }
    return init(args);
}

} // namespace util

} // namespace fivp

#endif /* __VRTLFI_UTIL_FRONTEND_HPP__ */
