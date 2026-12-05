// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file frontend.cpp
/// @date 2022-26-01
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "util/frontend.hpp"
#include "util/runtime_arguments.hpp"
#include "util/types.hpp"
#include "util/logging.hpp"
#include <iostream>
#include <fstream>
#include <filesystem>

#include <H5Cpp.h>
#include "util/h5_helper.hpp"

#include "util/logging.hpp"
using namespace fivp::util::logging;

namespace fivp
{
namespace util
{
namespace
{

boost::program_options::typed_value<std::string> *path_option(std::filesystem::path *destination)
{
    // Parse the whole CLI token as text. Stream extraction of filesystem::path
    // otherwise rejects spaces after CLI/response-file quotes have been removed.
    return boost::program_options::value<std::string>()->notifier([destination](const std::string &value)
                                                                  { *destination = value; });
}

} // namespace

int Frontend::init(std::vector<std::string> &args)
{
    std::filesystem::path elf_file_paths;
    std::string remote_debug_port;
    std::string simulation_start_mode;
    try
    {
        boost::program_options::options_description desc{ "Allowed options" };

        desc.add_options()
            // clang-format off
            ("help,h", "produce help message")
            ("args-file", boost::program_options::value<std::vector<std::string>>()->composing(),
                "read FIVP options from a response file; repeat for overlays. Direct CLI options override all files.")
            ("out,o", path_option(&(options_.output_directory_path_))->default_value("./"),
                "output path")
            ("etiss", path_option(&(options_.etiss_cfg_fpath_))->default_value(""),
                "etiss configuration file")
            ("vp", path_option(&(options_.vp_cfg_fpath_))->default_value(""),
                "virtual prototype configuration file")
            ("elfs", path_option(&elf_file_paths)->required(),
                "ELF files to load into soc memory")
            ("tgdb", boost::program_options::value<std::string>(&remote_debug_port)->default_value(""),
                "TCP port to host gdb server")
            ("pf", path_option(&(options_.pfplugins_cfg_fpath_))->required(),
                "ProxyFabric plugins configuration file")
            ("mode", boost::program_options::value<std::string>(&options_.simulation_mode_)->default_value("RTL"),
                "Target simulation level {RTL=default}.\n\
\t- RTL: Register Transfer Level\n\
\t- Standalone ISS mode is unavailable in this runtime")
            ("boot", boost::program_options::value<std::string>(&options_.boot_type_)->default_value(FIVP_DEFAULT_BOOT),
                "Boot (quick start) mode {NONE, CHECKPOINT, FAST_FORWARD_ISS}; default selected by the build profile.\n\
\t- NONE: Start simulation on targeted level from usual entry,\n\
\t- CHECKPOINT: Use a reference object to boot directly into a checkpoint state from where the simulation will continue, requires a checkpoint reference object (see --cro), or\n\
\t- FAST_FORWARD_ISS: Start on higher level Instruction Set Simulation (ISS), then switch down to RTL")
            ("converge", boost::program_options::value<std::string>(&options_.converge_type_)->default_value(FIVP_DEFAULT_CONVERGE),
                "Runtime convergence selection {NONE, TEST_MASK, TEST_SWITCHUP}; default selected by the build profile.\n\
\t- NONE: Direct RTL execution or reference/checkpoint preparation,\n\
\t- TEST_MASK: Mask/difference convergence configuration,\n\
\t- TEST_SWITCHUP: Convergence configuration with ISS state reporting.\n\
\tCheckpoint cooldown features are compiled into the executable; this option does not disable them. Use --force_rtl to bypass cooldown.")
            ("cro", path_option(&(options_.cro_fpath_))->default_value(""),
                "Checkpoint Reference Object (CRO) file path.")
            ("sro", path_option(&(options_.sro_fpath_))->default_value(""),
                "Switch-Down Reference Object (SRO) file path.")
            ("mro", path_option(&(options_.mro_fpath_))->default_value(""),
                "Mask Reference Object (MRO) directory path.")
            ("reference", boost::program_options::value<bool>(&(options_.reference_run_active_))->default_value(false)->implicit_value(true),
                "Build a Reference Object (CRO/SRO) for this simulation.")
            ("checkpoint_segment", boost::program_options::value<unsigned long>(&(options_.checkpoint_segment_))->default_value(0),
             "Uquintus only: capture an unaccelerated, fault-free continuation at this settled checkpoint cycle (positive).")
            ("checkpoint_interval,cpi", boost::program_options::value<unsigned long>(&(options_.checkpoint_interval_))->default_value(0),
                "Checkpoint generation interval of Checkpoint Reference Objects (CRO) for this simulation.")
            ("start_checkpoint,scp", boost::program_options::value<unsigned long>(&(options_.start_checkpoint_))->default_value(0),
                "Starting cycle of the checkpoint generation window interval. If 0, it begins from the start of the "
            "simulation.")
            ("end_checkpoint,ecp", boost::program_options::value<unsigned long>(&(options_.end_checkpoint_))->default_value(0),
                "End cycle of the checkpoint generation window interval. If 0, it continues generating checkpoints until the end of simulation.")
            ("faults", path_option(&(options_.fi_cfg_fpath_))->default_value(""),
                "fault injection configuration file {*.ini, *.xml} )")
            ("log", path_option(&options_.log_fpath_)->default_value(""),
                "optional log file path for vp reports")
            ("force_rtl", boost::program_options::value<bool>(&(options_.force_converge_rtl_))->default_value(false)->implicit_value(true),
                "Bypass dynamic and static cooldown and finish at RTL.")
            ("dump_macro_arch,dmparch", boost::program_options::value<bool>(&(options_.dump_macro_arch_))->default_value(false)->implicit_value(true),
                "Dump Macro Architecture")
            ("hash_memory,hash", boost::program_options::value<std::string>(&options_.dump_memory_intervals_)->default_value(""),
                "Dump Memory Regions. Split Regions with \";\". Define Regions around \":\". E.g., --hash_memory=\'1:2;0x4:0x80\'")
            ("h5_out_file,h5o", path_option(&options_.h5_out_fpath_)->default_value(""),
                "path to HDF5 output file on FS, e.g. path/to/file.hdf5")
            ("h5_out_group,h5g", path_option(&options_.h5_out_gpath_)->default_value(""),
                "path to hdf5 output group with  HDF5 file, e.g. Experiments/E_002")
            ("experiment_uid,exp_uid", boost::program_options::value<unsigned long>(&options_.experiment_uid_)->default_value(static_cast<unsigned long>(-1)),
                "The running experiment's unique id (UID)")
#if defined(DHASH_ENABLED)
            ("dhash_host_address,dhash_host", boost::program_options::value<std::string>(&options_.dhash_host_address_)->default_value(""),
                "Host address to the Dhash server, e.g., 127.0.0.1 if local")
            ("dhash_host_port,dhash_port", boost::program_options::value<unsigned long>(&options_.dhash_host_port_)->default_value(0),
                "Host TCP port of the Dhash server")
#endif
            ;
        // clang-format on

        auto vm = parse_runtime_arguments(args, desc);

        if (vm.count("help"))
        {
            // TODO: Add usage example
            std::cout << desc << std::endl;
            return 1;
        }

        boost::program_options::notify(vm);

        if (!SimulationLevel_type::_from_string_nothrow(options_.simulation_mode_.c_str()))
        {
            std::cerr << "There is no simulation mode (--mode) of type \"" << options_.simulation_mode_ << std::endl;
            return 2;
        }
        simulation_mode_ = SimulationLevel_type::_from_string(options_.simulation_mode_.c_str());
        if (simulation_mode_ == +SimulationLevel_type::ISS)
        {
            std::cerr << "Standalone --mode ISS is not implemented by this runtime; use --mode RTL. "
                         "ISS acceleration is selected through --boot on cores that support it."
                      << std::endl;
            return 2;
        }

        if (!Boot_type::_from_string_nothrow(options_.boot_type_.c_str()))
        {
            std::cerr << "There is no boot mode (--boot) of type \"" << options_.boot_type_ << std::endl;
            return 2;
        }
        boot_type_ = Boot_type::_from_string(options_.boot_type_.c_str());

        if (!Converge_type::_from_string_nothrow(options_.converge_type_.c_str()))
        {
            std::cerr << "There is no converge mode (--converge) of type \"" << options_.converge_type_ << std::endl;
            return 2;
        }
        converge_type_ = Converge_type::_from_string(options_.converge_type_.c_str());

        if (options_.reference_run_active_ && (options_.experiment_uid_ != static_cast<unsigned long>(-1)))
        {
            LOG_WARNING("Reference Run! Force Experiment Number (--experiment_uid) to \"-1\".");
            options_.experiment_uid_ = static_cast<unsigned long>(-1);
        }

        std::cout << "Output directory:" << options_.output_directory_path_ << std::endl;
        std::cout << "ETISS configuration file: " << options_.etiss_cfg_fpath_ << std::endl;
        std::cout << "virtual protoype configuration file: " << options_.vp_cfg_fpath_ << std::endl;
        std::cout << "ELF files to load into soc memory: " << elf_file_paths << std::endl;
        std::cout << "TGDB TCP port [-1:deactivated]: " << remote_debug_port << std::endl;
        std::cout << "ProxyFabric configuration file: " << options_.pfplugins_cfg_fpath_ << std::endl;
        std::cout << "Faults configuration: " << options_.fi_cfg_fpath_ << std::endl;
        std::cout << "Build profile: " << FIVP_BUILD_MODE << std::endl;
        std::cout << "Simulation mode: " << simulation_mode_._to_string() << std::endl;
        std::cout << "Boot mode: " << boot_type_._to_string() << std::endl;
        std::cout << "Converge Mode: " << converge_type_._to_string() << std::endl;

        if (options_.checkpoint_segment_ &&
            (boot_type_ != +Boot_type::CHECKPOINT || options_.reference_run_active_ ||
             !options_.fi_cfg_fpath_.empty() || converge_type_ != +Converge_type::NONE ||
             !options_.force_converge_rtl_ || !options_.dhash_host_address_.empty()))
        {
            std::cerr << "checkpoint_segment requires Uquintus CHECKPOINT boot, --force_rtl, --converge NONE, "
                         "and no faults, reference generation or Dhash server"
                      << std::endl;
            return 2;
        }

        // ASSERT CHECKPOINT CONFIGURATION (needs checkpoint reference file)
        if (boot_type_ == +Boot_type::CHECKPOINT)
        {
            if (options_.cro_fpath_.string() == "")
            {
                std::cerr << "Boot type CHECKPOINT requires a Checkpoint Reference Object file (--cro)!" << std::endl;
                return 2;
            }
            else
            {
                if (options_.reference_run_active_)
                {
                    if (options_.checkpoint_interval_ == 0)
                    {
                        std::cerr << "Need to specify a Checkpoint interval (--checkpoint_interval) when generating "
                                     "Checkpoint "
                                     "Reference Objects (--cro)!"
                                  << std::endl;
                        return 2;
                    }
                    if (options_.start_checkpoint_ > options_.end_checkpoint_)
                    {
                        std::cerr
                            << "Start of the checkpointing interval needs to be smaller than the end of the interval "
                               "to properly generate the checkpoints."
                            << std::endl;
                        return 2;
                    }
                }

                std::fstream cro_file;
                cro_file.open(options_.cro_fpath_.string(), std::fstream::in);
                if (!cro_file)
                {
                    if (!options_.reference_run_active_)
                    {
                        std::cout << "Cannot open Checkpoint Reference Objects (--cro) [" << options_.cro_fpath_ << "]!"
                                  << " Will fall back to no checkpoint." << std::endl;
                    }
                }
                else
                {
                    cro_file.close();
                }
            }
        }

        // ASSERT FAST_FORWARD_ISS CONFIGURATION (needs checkpoint reference file)
        if (boot_type_ == +Boot_type::FAST_FORWARD_ISS)
        {
            if (options_.sro_fpath_.string() == "")
            {
                std::cerr << "Boot type FAST_FORWARD_ISS requires a Switch-down Reference Object file (--sro)!"
                          << std::endl;
                return 2;
            }
            else
            {
                std::fstream sro_file;
                sro_file.open(options_.sro_fpath_.string(), std::fstream::in);
                if (!sro_file && !options_.reference_run_active_)
                {
                    std::cerr << "Cannot open Switch-down Reference Object file (--sro)[" << options_.sro_fpath_ << "]!"
                              << std::endl;
                    return 2;
                }
            }
        }

#if !defined(DHASH_ENABLED)
        // ASSERT that there is a Mask Reference Object (MRO) path given in case of converge tests
        if (!options_.reference_run_active_ && !options_.force_converge_rtl_ &&
            ((converge_type_ == +Converge_type::TEST_MASK) || (converge_type_ == +Converge_type::TEST_SWITCHUP)))
        {
            if (options_.mro_fpath_.string() == "")
            {
                util::logging::LOG_ERROR("Converge type TEST_MASK and TEST_SWITCHUP require a path to a Mask Reference "
                                         "Object (directory or HDF5).");
                return 2;
            }
            else if (H5::H5File::isHdf5(options_.mro_fpath_.c_str()))
            {
                // test whether we can open the HDF5
                mro_type_ = MaskReferenceObject_type::MRO_HDF5;
                if (!H5::H5File::isAccessible(options_.mro_fpath_.c_str()))
                {
                    util::logging::LOG_ERROR("(MRO) Specified HDF5 is not accessible.");
                    return 2;
                }
            }
            else if (!std::filesystem::exists(options_.mro_fpath_.string()))
            {
                // no directory for MRO created yet. Do it now.
                util::logging::LOG_DEBUG("FRONTEND: Creating MRO directory tree [", options_.mro_fpath_.c_str(), "]");
                if (!std::filesystem::create_directory(options_.mro_fpath_.c_str()))
                {
                    util::logging::LOG_ERROR("FRONTEND: Could not create MRO directory.");
                    return -1;
                }
                goto MRO_WARN_FS;
            }
            else
            {
            MRO_WARN_FS:
                mro_type_ = MaskReferenceObject_type::MRO_FS;
                util::logging::LOG_WARNING(
                    "FRONTEND: (MRO) will be hosted in standard filesystem with binaries as objects. Not a good idea!");
            }
        }
#endif

        if (options_.h5_out_fpath_.string() != "")
        {
            if (H5::H5File::isHdf5(options_.h5_out_fpath_.c_str()))
            {
                // test whether we can open the HDF5
                out_type_ = Output_type::HDF5;
                if (!H5::H5File::isAccessible(options_.h5_out_fpath_.c_str()))
                {
                    util::logging::LOG_ERROR("(OUT) Specified HDF5 is not accessible.");
                    return 2;
                }
                else
                {
                    auto file = H5::H5File(options_.h5_out_fpath_.c_str(), H5F_ACC_RDONLY);
                    if (!_group_exists(file, options_.h5_out_gpath_))
                    {
                        util::logging::LOG_ERROR("(OUT) Specified HDF5 group in output database is not accessible.");
                        return 2;
                    }
                }
            }
        }
        else
        {
            out_type_ = Output_type::FS;
        }

        std::fstream etiss_base_cfg_file;
        etiss_base_cfg_file.open(options_.etiss_cfg_fpath_.string(), std::fstream::in);

        if (!etiss_base_cfg_file)
        {
            util::logging::LOG_FATAL("Could not open ETISS base config at [", options_.etiss_cfg_fpath_.string(), "]!");
            return -2;
        }
        //{
        // options_.etiss_cfg_fpath_ = (temp_directory_path_ / "etiss.ini"); // dummy etiss ini file
        options_.etiss_cfg_fpath_ = (options_.output_directory_path_ / "etiss.ini");
        // etiss_base_cfg_file.open(options_.etiss_cfg_fpath_.string(),
        //                              std::fstream::in | std::fstream::out | std::fstream::trunc);
        //  etiss_base_cfg_file << "\n";
        // }

        if (etiss_base_cfg_file.is_open())
        {
            // std::ofstream config_file(temp_config_file_path_.string());
            std::ofstream config_file(options_.etiss_cfg_fpath_.string());
            if (!config_file.is_open())
            {
                util::logging::LOG_FATAL("Could not open ETISS out config at [", options_.etiss_cfg_fpath_.string(),
                                         "]!");
                return -2;
            }
            else
            {
                std::string line;
                while (std::getline(etiss_base_cfg_file, line))
                {
                    config_file << line << std::endl;
                }
                etiss_base_cfg_file.close();

                if (elf_file_paths != "")
                {
                    config_file << "[StringConfigurations]" << std::endl
                                << " vp.elf_file=" << elf_file_paths.string() << std::endl;
                }

                if (remote_debug_port != "")
                {
                    config_file << "[Plugin gdbserver]" << std::endl
                                << " plugin.gdbserver.port=" << remote_debug_port << std::endl;
                }

                config_file.close();

                if (!config_file)
                {
                    util::logging::LOG_ERROR("Could not write ETISS out config at [",
                                             options_.etiss_cfg_fpath_.string(), "]!");
                    return -2;
                }
            }
        }

        // ETISS receives only the generated configuration selected through FIVP.
        etiss_init_ = std::make_unique<etiss::Initializer>(get_etiss_config_path());
    }
    catch (std::exception &e)
    {
        std::cerr << "Error: " << e.what() << "\n";
        return -2;
    }
    catch (...)
    {
        std::cerr << "Unknown error!" << "\n";
        return -2;
    }

    return 0;
}

Frontend::Frontend(std::vector<std::string> &args)
    : Frontend()
{
    init(args);
}
// #include <boost/filesystem.hpp> // for unique path
Frontend::Frontend(void)
//: temp_directory_path_(std::filesystem::temp_directory_path() / boost::filesystem::unique_path().string())
{
    // temp_config_file_path_ = temp_directory_path_ / "config.ini";
    // std::cout << "> temporaries:" << temp_config_file_path_ << std::endl;
    // std::filesystem::create_directories(temp_directory_path_);
}

/*
Frontend::~Frontend(void)
{
#if defined(DEBUG_BUILD)
    util::logging::LOG_DEBUG("> (in debug) skip remove all temporaries");
#else
    try
    {
        for (auto& path : std::filesystem::directory_iterator(temp_directory_path_))
        {
            auto succ = std::filesystem::remove(path);
        }
        std::filesystem::remove(temp_directory_path_);
        //std::filesystem::remove_all(base_path);
    }
    catch (const std::exception &e)
    {
        util::logging::LOG_ERROR(e.what(), "Failed to delete file in [", temp_directory_path_.string(), "]");
        //fmt::print("{}\n", e.what());
    }
    // auto n = std::filesystem::remove_all(temp_directory_path_);
    //std::cout << std::endl << "> remove all temporaries" << std::endl;
    util::logging::LOG_INFO("> remove all temporaries in [", temp_directory_path_.string(), "]");

    //util::logging::LOG_INFO(">> ", std::to_string(n), "files and directories remvoed.");
#endif
}
*/

} // namespace util
} // namespace fivp
