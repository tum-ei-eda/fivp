// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cv32e40p/vp/transmuxer_bhv_checkpoint.cpp
/// @date 2023-08-21
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "vp/transmuxer.h"
#include "multilevel/checkpoint_restore.hpp"
#include "multilevel/cv32_checkpoint.hpp"
#include "vp/rtlcpu.h"

#include "fivpcore.hpp"

#include "multilevel/fault_injector.hpp"
#include "multilevel/cpu_mux_structure.hpp"
#include "multilevel/cpu_mux_behavior.hpp"
#include "multilevel/switch_system.hpp"

#include "verilated.h"
#include "verilated_save.h"

#include "util/logging.hpp"
#include "util/private_mem.hpp"

#include <boost/functional/hash.hpp>
#include "Vcv32e40p_top_vrtlmod_diffapi.hpp"

#include "dhash/dhash.hpp"
#include "dhash/shash.hpp"
#include "dhash/dhash_client.hpp"

MuxEvent_type TransMuxer::do_construct_cros(std::list<unsigned long> const &cro_ids)
{

    static auto &faulty_switch_and_tandem_enable = get_faulty_signals().switch_and_tandem_enable_;
    static auto &ref_switch_and_tandem_enable = get_reference_signals().switch_and_tandem_enable_;

    static auto &faulty_cpu = get_faultyRTL_cpu();
    static auto &reference_cpu = get_referenceRTL_cpu();

#if defined(DHASH_ENABLED)
    bool dhash_client_started = false;
    // ============================================================================================================
    // Dhash Server Preperation: Launch the TCP Dhash Client and connect to the Dhash server defined by the CLI of
    // this experiment
    std::string const &host_address = fivpcore_.frontend().get_dhash_host_address();
    std::size_t experiment_number = fivpcore_.frontend().get_experiment_uid();
    unsigned long host_port = fivpcore_.frontend().get_dhash_host_port();
    boost::asio::io_context io_context;
    dhash::TCP_Client client(io_context, host_address, std::to_string(host_port));
    if (host_address != "")
    {
        client.start();
        dhash_client_started = true;
    }
    // ============================================================================================================
#endif

    // enable tracing
    faulty_switch_and_tandem_enable.write(1);
    ref_switch_and_tandem_enable.write(1);

    std::list<unsigned long> local_cro_ids =
        cro_ids; // if we do cro_ids based on intervals this list grows as simulation time progresses
    auto interval = fivpcore_.frontend().get_checkpoint_interval();
    // retrieve number of checkpoints
    // set mux state to clock cycle enabled reference run one.
    auto time_stamp = sc_core::sc_time_stamp();
    std::stringstream ss;
    ss << "[time_stamp=" << time_stamp << "]";
    fivp::util::logging::LOG_OBLIGAT("TransMuxer::do_construct_cros() constructing checkpoint at ", ss.str());
    if (time_stamp != SC_ZERO_TIME)
    {
        fivp::util::logging::LOG_ERROR("TransMuxer::do_construct_cros() continuing from non-zero simulation time. ",
                                       ss.str());
        return MuxEvent_type::CHECKPOINT_REFERENCE_RUN_ERROR;
    }

    std::filesystem::path cro_path{ fivpcore_.frontend().get_cro_path() };
    if (!std::filesystem::exists(cro_path))
    {
        std::filesystem::create_directory(cro_path);
    }
    std::ofstream pc_bin_ofile;
    pc_bin_ofile.open((cro_path / "pc.bin").string().c_str(), ios::binary | ios::out);
    // pc_bin_ofile << "TODO: Replace this with code that traces the program counter!" << std::endl;

    switch_status_ = SwitchStatus::rtl_ref_active;

    std::map<unsigned long long, unsigned long> uid_ctr_map{};

    if (rst_i_.read())
    {
        wait(rst_i_.negedge_event()); ///< wait for initial reset cycles to finish. Can take a few cycles.
    }

    fivp::cc_t cycle_count = fivpcore_.get_time<fivp::cc_t>();
#if defined(EOS_DIFF)
    bool eos_encounter = false;
    while (!eos_encounter)
#else
    while (fivpcore_.check_runtime_exit() ==
           +RuntimeExitManager_type::CONTINUE) // this comparison might be quite slow since it checks the runtime
                                               // manager plugin every cycle. Hopefully this is not too problematic
                                               // since we only do one reference run for all checkpoints
#endif
    {
        if (!CpuMultiplexerStructureBase::wait_event_syncedfivp(clk_i_.negedge_event()))
        {
            // FIVP stopped
            fivp::util::logging::LOG_DEBUG("do_construct_cros: Signal from FIVP to terminate!");
            break;
        }
        ++cycle_count;

#if defined(EOS_DIFF)
        eos_encounter = fivpcore_.check_runtime_exit() != +RuntimeExitManager_type::CONTINUE;
#endif

        if (fivpcore_.frontend().full_checkpoint_interval() ||
            (fivpcore_.frontend().get_start_checkpoint() <= cycle_count &&
             fivpcore_.frontend().get_end_checkpoint() >= cycle_count)
#if defined(EOS_DIFF)
            || eos_encounter
#endif
        )
        {

            if (interval > 0)
            {
                if (((cycle_count) % interval) == 0
#if defined(EOS_DIFF)
                    || eos_encounter
#endif
                )
                {
                    local_cro_ids.emplace_back(cycle_count); // new checkpoint encountered
                }
            }

            // generate checkpoint data.
            auto cro_iter = std::find(local_cro_ids.begin(), local_cro_ids.end(), cycle_count);
            if (cro_iter != local_cro_ids.end())
            {
                LOG_DEBUG("[CRG]: Create checkpoint at cc[", std::to_string(cycle_count), "]");
                auto id = *cro_iter;
                std::ofstream out;
                std::filesystem::path cro_path{ fivpcore_.frontend().get_cro_path() };
                cro_path = cro_path / std::to_string(id).c_str();
                if (!std::filesystem::exists(cro_path))
                {
                    // delete all old files here. -> NAH this is too risky. What if pathing gets messed up...
                    // std::filesystem::remove_all(cro_path);
                    std::filesystem::create_directory(cro_path); // create the cro ID directory.
                }

                VerilatedSave c_serialize;
                c_serialize.open((cro_path / "referenceRTL_cpu.bin").string().c_str());
                c_serialize << reference_cpu.rtl_->vrtl_;
                c_serialize.close();

                auto *memory = fivpcore_.getMem();
                const privateMem *m_ = static_cast<const privateMem *>(memory);
                auto content = m_->getMem();
                out.open((cro_path / "memory.bin").string().c_str(), /*ios::binary |*/ ios::out);
                out.write(reinterpret_cast<const char *>(content.data()), content.size());
                out.close();

                auto sys_hashes = generate_system_hashes();
                out.open((cro_path / "syshashes.bin").string().c_str(), ios::binary | ios::out);
                if (__UNLIKELY(!out.is_open()))
                {
                    fivp::util::logging::LOG_ERROR("TransMuxer::do_construct_cros could not open new System Hash "
                                                   "Reference Object file handle for path[",
                                                   (cro_path / "syshashes.bin").string(), "]");
                    return MuxEvent_type::CHECKPOINT_REFERENCE_RUN_ERROR;
                }
                else
                {
                    fivp::util::logging::LOG_DEBUG("Writing System Hash Reference Object MRO [",
                                                   (cro_path / "syshashes.bin").string(), "]");
                    for (const auto &e : sys_hashes)
                    {
                        out.write((const char *)(&e), sizeof(vrtlfi::td::UniqueElementTriplet));
                    }
                    out.close();
                }
                // ========================================================================================================
#if defined(DHASH_ENABLED)
#if defined(DYNAMIC_SYSHASH_ENABLED)
                std::size_t sys_hash =
                    dyn_syshash_; // dynamic SYS hash is constructed by the TLM interface. NOTE: the "dynamic" and
                                  // "static" hashes of a checkpoint are not equivalent! Dynamic are chained with
                                  // throughout the simulation time
                out.open((cro_path / "dyn_syshash.bin").string().c_str(), ios::binary | ios::out);
                if (__UNLIKELY(!out.is_open()))
                {
                    fivp::util::logging::LOG_ERROR("TransMuxer::do_construct_cros could not open new System Hash "
                                                   "Reference Object file handle for path[",
                                                   (cro_path / "dyn_syshash.bin").string(), "]");
                    return MuxEvent_type::CHECKPOINT_REFERENCE_RUN_ERROR;
                }
                else
                {
                    fivp::util::logging::LOG_INFO("Writing System Hash Reference Object Dynamic SYS-hash restoration [",
                                                  (cro_path / "dyn_syshash.bin").string(), "]");
                    out.write((const char *)(&sys_hash), sizeof(std::size_t));
                    out.close();
                }
#else
#if defined(SYS_DIFF)
                std::size_t sys_hash = fivp::hash_mro(
                    cycle_count,
                    {}); // its empty so should just return the seed, which is the current clock cycle (ccc)
#else // defined(SYS_DIFF)
                std::size_t sys_hash =
                    generate_system_hashes()[0].val_; // this generates a "static" SYS hash by performing a byte-wise
                                                      // hash_range over the memory components of our SYS
#endif
#endif

#if defined(SERIALIZED_DUT_HASH_ENABLED)
                dhash::HashSerialize dut_serialize;
                dut_serialize << faulty_cpu.rtl_->vrtl_;
                std::size_t dut_hash = dut_serialize.hash(cycle_count);
#else
                std::size_t dut_hash = cycle_count; ///< should be just the cycle count
#endif
                if (dhash_client_started)
                {
                    dhash::Request req;
                    req.type_ = dhash::Request::type_t::CHECK_MODIFY_MRO;
                    req.payload_ = {
                        .sim_sys_hash_ = sys_hash, ///< the hashed system state
                        .sim_vrtl_hash_ =
                            dut_hash, ///< the hashed vRTL, is always 0 because we are constructing references
                        .sim_current_cycle_ = cycle_count, ///< the current simulation cycle of the client
                        .sim_exp_nmb_ = experiment_number  ///< the experiment number that sent the request.
                    };
                    // TODO: this will launch a blocking request. We might want to implement a timeout soon, for cases
                    // where the Dhash Server crashed or does not respond
                    dhash::Response rsp = client.try_mro_blocking(req);
                    switch (rsp.type_)
                    {
                    case dhash::Response::type_t::FOUND:
                        break;
                    case dhash::Response::type_t::NOT_FOUND:
                        break;
                    case dhash::Response::type_t::MISMATCHING_ID:
                    {
                        fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_DHASH_RESPONSE_VERIFICATION);
                        LOG_ERROR("[Dhash Client] Request/Response pair mismatching IDs:\nreq:\n:", req._to_string(),
                                  "\nrsp:\n", rsp._to_string());
                        return MuxEvent_type::CONVERGE_ERROR;
                    }
                    case dhash::Response::type_t::TIMEOUT: // TODO: not implemented yet!
                    {
                        fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_DHASH_SERVER_TIMEOUT);
                        LOG_ERROR("[Dhash Client] Request timeout\nreq:\n:", req._to_string());
                        return MuxEvent_type::CHECKPOINT_REFERENCE_RUN_ERROR;
                    }
                    case dhash::Response::type_t::NONE:
                        [[fallthrough]];
                    case dhash::Response::type_t::INVALID_REQUEST:
                        [[fallthrough]];
                    default:
                    {
                        fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_DHASH_REQUEST_INVALID);
                        LOG_ERROR("[Dhash Client] Invalid request\nreq:\n:", req._to_string());
                        return MuxEvent_type::CHECKPOINT_REFERENCE_RUN_ERROR;
                    }
                    }
                }
                // ========================================================================================================
#endif
                fivp::CV32CheckpointInterface interface;
                auto &if_values = interface.bytes;

                if (!CpuMultiplexerStructureBase::wait_event_syncedfivp(clk_i_.posedge_event()))
                {
                    // FIVP stopped
                    fivp::util::logging::LOG_DEBUG("do_construct_cros: Signal from FVIP to terminate!");
#if defined(EOS_DIFF)
                    if (!eos_encounter)
#endif
                        break;
                }

                interface = fivp::CV32CheckpointInterface::capture(faulty_cpu, cycle_count);
                out.open((cro_path / "referenceRTL_if.bin").string().c_str());
                out.write(reinterpret_cast<const char *>(if_values.data()), if_values.size());
                out.close();
#if defined(EOS_DIFF)
                if (eos_encounter)
                    break;
#endif
            }
        }
        else
        {
            // the following wait for posedge is to align the timestamp such that a boot will fast-forward correctly if
            // we did a checkpoint in this iteration we already did a pos-edge
            if (!CpuMultiplexerStructureBase::wait_event_syncedfivp(clk_i_.posedge_event()))
            {
                // FIVP stopped
                fivp::util::logging::LOG_DEBUG("do_construct_cros: Signal from FVIP to terminate!");
                break;
            }
        }
        auto time_stamp_ps = static_cast<unsigned long long>(sc_core::sc_time_stamp().to_seconds() * 1e12);

        auto e = fivp::uid_data_t{
            cycle_count, vrtl_core_.IP.read(), 0, time_stamp_ps //, sc_core::sc_time_stamp()
        };

        auto mapentry = uid_ctr_map.find(e.pc_);
        if (mapentry == uid_ctr_map.end())
        {
            uid_ctr_map[e.pc_] = 0;
        }
        e.occurence_ = ++uid_ctr_map[e.pc_];
        pc_bin_ofile.write((const char *)(&e), sizeof(fivp::uid_data_t));
    }

    pc_bin_ofile.close();

    // if all ok then return
    fivpcore_.set_simulation_event_flag(SimulationEventFlags::CHECKPOINT_CREATE_SUCCESSFUL);
    return MuxEvent_type::CHECKPOINT_REFERENCE_RUN_DONE;

    // else return error
    fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_CHECKPOINT_CREATE);
    return MuxEvent_type::CHECKPOINT_REFERENCE_RUN_ERROR;
}

MuxEvent_type TransMuxer::do_switch_down_checkpoint(fivp::uid_entry_t switch_uid)
{
    return fivp::detail::restore_checkpoint<true>(
        fivpcore_, switch_uid, switch_status_,
        [this]
        {
            get_faulty_signals().switch_and_tandem_enable_.write(1);
            get_reference_signals().switch_and_tandem_enable_.write(1);
        },
        [this](std::filesystem::path const &cro_path)
        {
            auto &faultyRTL_cpu = get_faultyRTL_cpu();
            auto &referenceRTL_cpu = get_referenceRTL_cpu();
            VerilatedRestore c_restore;
            c_restore.open((cro_path / "referenceRTL_cpu.bin").string().c_str());
            if (c_restore.isOpen() != true)
            {
                fivp::util::logging::LOG_ERROR("TransMuxer::do_switch_down_checkpoint() - Failed to restore from [",
                                               cro_path.string(), "]");
                return false;
            }
            c_restore >> faultyRTL_cpu.rtl_->vrtl_;
            c_restore.close();
#if !defined(DISABLE_DYNAMIC_COOLDOWN_STAGE) // only restore second core if we are also using it
            c_restore.open((cro_path / "referenceRTL_cpu.bin").string().c_str()); // need to reload again from file
            if (c_restore.isOpen() != true)
            {
                fivp::util::logging::LOG_ERROR("TransMuxer::do_switch_down_checkpoint() - Failed to restore from [",
                                               cro_path.string(), "]");
                return false;
            }
            c_restore >> referenceRTL_cpu.rtl_->vrtl_;
            c_restore.close();
#endif /*!defined(DISABLE_DYNAMIC_COOLDOWN_STAGE)*/

            std::ifstream in;
            in.open((cro_path / "memory.bin").string().c_str(), ios::in);

            std::vector<uint8_t> content(fivpcore_.getMem()->params_.size_);
            in.read(reinterpret_cast<char *>(content.data()), fivpcore_.getMem()->params_.size_);
            in.close();

            const privateMem *m_ = static_cast<const privateMem *>(fivpcore_.getMem());
            m_->setMem(content);

#if defined(DHASH_ENABLED) && defined(DYNAMIC_SYSHASH_ENABLED)
            // restore the dynamic sys hash for this checkpoint
            in.open((cro_path / "dyn_syshash.bin").string().c_str(), ios::in);
            if (__UNLIKELY(!in.is_open()))
            {
                fivp::util::logging::LOG_ERROR("TransMuxer::do_switch_down_checkpoint could not open System Hash "
                                               "Reference Object file handle from path[",
                                               (cro_path / "dyn_syshash.bin").string(), "]");
                return false;
            }
            in.read(reinterpret_cast<char *>(&dyn_syshash_), sizeof(std::size_t));
            in.close();
#endif

            fivp::CV32CheckpointInterface interface;
            auto &if_values = interface.bytes;

            in.open((cro_path / "referenceRTL_if.bin").string().c_str());
            in.read(reinterpret_cast<char *>(if_values.data()), if_values.size());
            in.close();

            interface.restore(faultyRTL_cpu, fivpcore_.get_time<fivp::cc_t>());

#if !defined(DISABLE_DYNAMIC_COOLDOWN_STAGE) // only restore second core if we are also using it
            std::memset(if_values.data(), 0, if_values.size());
            in.open((cro_path / "referenceRTL_if.bin").string().c_str());
            in.read(reinterpret_cast<char *>(if_values.data()), if_values.size());
            in.close();

            interface.restore(referenceRTL_cpu, fivpcore_.get_time<fivp::cc_t>());

            // TODO: assert(faulty_and_reference_cpu_aligned() && "Faulty and Reference Cores misaligned!");
            // could be also done via the Diff API:
            auto fi = std::dynamic_pointer_cast<fivp::FaultInjector<VRTLMODAPI, VRTLMODAPI_DIFF>>(fault_injector_);

            auto faulty_target = fi->diff_api_->compare_fast(nullptr); // start with nullptr (first check) or found diff
            // target from last check (most likely diff again)
            if (faulty_target != nullptr)
            {
                fivp::util::logging::LOG_ERROR(
                    "TransMuxer::do_switch_down(): Failed to align Faulty and Reference core."
                    "First misaligned target encountered [",
                    faulty_target->get_name(), "]");
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_CHECKPOINT_RESTORE_MISALIGN);
                return false;
            }
#endif
            return true;
        });
}

int TransMuxer::do_restore_refcore_from_checkpoint(std::filesystem::path const &cro_dir)
{
    fivp::util::logging::LOG_DEBUG("Restoring Reference Core from [", cro_dir.string(), "]");
    static auto &referenceRTL_cpu = get_referenceRTL_cpu();

    // Restore the VRTL core from file (deserialize)
    VerilatedRestore c_restore;
    c_restore.open((cro_dir / "referenceRTL_cpu.bin").string().c_str());
    if (c_restore.isOpen() != true)
    {
        fivp::util::logging::LOG_ERROR("TransMuxer::do_restore_refcore_from_checkpoint() - Failed to restore from [",
                                       cro_dir.string(), "]");
        return -1;
    }
    c_restore >> referenceRTL_cpu.rtl_->vrtl_;
    c_restore.close();

    fivp::CV32CheckpointInterface interface;
    auto &if_values = interface.bytes;

    std::ifstream in;
    in.open((cro_dir / "referenceRTL_if.bin").string().c_str());
    in.read(reinterpret_cast<char *>(if_values.data()), if_values.size());
    in.close();

    wait(SC_ZERO_TIME); // could be driven by RTL thread before
    wait(SC_ZERO_TIME); // could be driven by RTL thread before
    interface.restore(referenceRTL_cpu, fivpcore_.get_time<fivp::cc_t>());
    return 0; // TODO needs new signals
}

int TransMuxer::memcmp_sim_vs_checkpoint(std::filesystem::path const &cro_dir) const
{
    static std::vector<uint8_t> mem_from_file;
    static privateMem const *mem = static_cast<privateMem const *>(fivpcore_.getMem());

    if (mem_from_file.size() == 0)
    {
        mem_from_file.resize(fivpcore_.getMem()->params_.size_);
    }
    // load the checkpoint memory
    std::ifstream in;
    in.open((cro_dir / "memory.bin").string().c_str(), ios::in);
    in.read(reinterpret_cast<char *>(mem_from_file.data()), fivpcore_.getMem()->params_.size_);
    in.close();

    // compare raw pointers:
    const privateMem *m_ = static_cast<const privateMem *>(fivpcore_.getMem());
    std::vector<uint8_t> const &sim_mem = m_->getMem();

    // 0: if memories are equal in value.
    return std::memcmp(sim_mem.data(), mem_from_file.data(), fivpcore_.getMem()->params_.size_);
}

std::vector<vrtlfi::td::UniqueElementTriplet> TransMuxer::generate_system_hashes(void) const
{
    static std::vector<uint8_t> const &sim_mem = static_cast<privateMem const *>(fivpcore_.getMem())->getMem();

    // uint64_t h = boost::hash_range<uint8_t *>(sim_mem.data(), sim_mem.data() + sim_mem.size());
    uint64_t h = boost::hash_range(sim_mem.begin(), sim_mem.end());
    std::vector<vrtlfi::td::UniqueElementTriplet> ret{ { static_cast<uint16_t>(-1), 0, h } };
    return ret;
}

#if defined(SYS_DIFF)
std::vector<vrtlfi::td::UniqueElementTriplet> TransMuxer::generate_system_diff(std::filesystem::path const &cro_dir)
{
    // TODO: some ideas to accelerate this
    //  - use STL (see std::mismatch in tests/test_memdiff.cpp)
    //  - merge with dynamic check from transaction combine hash
    static std::vector<uint8_t> mem_from_file;
    static std::vector<uint8_t> const &sim_mem = static_cast<privateMem const *>(fivpcore_.getMem())->getMem();

    if (mem_from_file.size() == 0)
    {
        mem_from_file.resize(fivpcore_.getMem()->params_.size_);
    }
    // load the checkpoint memory
    std::ifstream in;
    in.open((cro_dir / "memory.bin").string().c_str(), ios::in);
    in.read(reinterpret_cast<char *>(mem_from_file.data()), fivpcore_.getMem()->params_.size_);
    in.close();

    ////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // sort and uniquify the DEF addresses such that we can also hash this DIFF afterwards
    // TODO insert algorithm sorts itself
    // def_addrs_.sort();
    // def_addrs_.unique();
    ////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    const auto base_addr = fivpcore_.getMem()->params_.base_addr_;
    const auto base_size = fivpcore_.getMem()->params_.size_;
    std::vector<vrtlfi::td::UniqueElementTriplet> ret{};

    // for (const auto &da : def_addrs_)
    for (std::size_t rel_da_off = 0; rel_da_off < base_size; rel_da_off += 8)
    {
        // std::size_t rel_da_off = da - base_addr;
        // if (rel_da_off > base_size)
        //     continue;
        if (uint64_t d = *((const uint64_t *)(sim_mem.data() + rel_da_off)) ^
                         *((const uint64_t *)(mem_from_file.data() + rel_da_off)))
        {
            uint64_t da = base_addr + rel_da_off;
            if (__UNLIKELY(da & 0xFFFFFFFF00000000))
            {
                LOG_FATAL("Current SYS_DIFF only allows 32-bit addresses! Given [0x", TO_HEXSTR_064(da), "]!");
            }
            ret.push_back({ (uint16_t)(da), (uint16_t)(da >> 16), d });
        }
    }
    /*
    for (std::size_t off = 0; off < base_size; off+=8)
    {
        if (uint64_t d =
                *((const uint64_t *)(sim_mem.data() + off)) ^ *((const uint64_t *)(mem_from_file.data() + off)))
        {
            auto da = base_addr+off;
            if (__UNLIKELY((da) & 0xFFFFFFFF00000000))
            {
                LOG_FATAL("Current SYS_DIFF only allows 32-bit addresses! Given [0x", TO_HEXSTR_064(da), "]!");
            }
            ret.push_back({(uint16_t)(da), (uint16_t)(da >> 16), d});
        }
    }
    */
    return ret;
}
#endif
