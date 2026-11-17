// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cv32e40s/vp/transmuxer_bhv_checkpoint.cpp
/// @date 2023-11-20
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "vp/transmuxer.h"
#include "multilevel/checkpoint_restore.hpp"
#include "multilevel/cv32e40s_checkpoint.hpp"
#include "vp/rtlcpu.h"

#include "fivpcore.hpp"

#include "multilevel/fault_injector.hpp"
#include "multilevel/cpu_mux_structure.hpp"
#include "multilevel/cpu_mux_behavior.hpp"
#include "multilevel/switch_system.hpp"

#include "verilated.h"
#include "verilated_save.h"
#include "Vcv32e40s_vrtlmod_diffapi.hpp"

#include "util/logging.hpp"
#include "util/private_mem.hpp"

MuxEvent_type TransMuxer::do_construct_cros(std::list<unsigned long> const &cro_ids)
{

    static auto &faulty_switch_and_tandem_enable = get_faulty_signals().switch_and_tandem_enable_;
    static auto &ref_switch_and_tandem_enable = get_reference_signals().switch_and_tandem_enable_;

    static auto &faulty_cpu = get_faultyRTL_cpu();

    // enable tracing
    faulty_switch_and_tandem_enable.write(1);
    ref_switch_and_tandem_enable.write(1);

    std::list<unsigned long> local_cro_ids =
        cro_ids; // if we do cro_ids based on intervals this list grows as simulation time progresses
    auto interval = fivpcore_.frontend().get_checkpoint_interval();
    // retrieve number of checkpoints
    // set mux state to clock cycle enabled reference run one.
    unsigned long long cycle_count = 0;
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
        wait(rst_i_.negedge_event()); ///< wait for initial reset cycles to finish.
    }

    while (fivpcore_.check_runtime_exit() ==
           +RuntimeExitManager_type::CONTINUE) // this comparison might be quite slow since it checks the runtime
                                               // manager plugin every cycle. Hopefully this is not too problematic
                                               // since we only do one reference run for all checkpoints
    {
        // Wait for a real cycle before recording state. At the initial callback
        // SystemC is still at time zero and no RTL edge has run yet.
        if (!CpuMultiplexerStructureBase::wait_event_syncedfivp(clk_i_.posedge_event()))
        {
            fivp::util::logging::LOG_DEBUG("do_construct_cros: Signaled from FIVP to terminate!");
            break;
        }
        auto new_cycle = fivpcore_.get_time<fivp::cc_t>();
        if (new_cycle == 0)
            continue; // The clock's initial positive edge is a time-zero delta.
        if (new_cycle == cycle_count)
        {
            fivp::util::logging::LOG_ERROR(
                "TransMuxer::do_construct_cros(): Tried to construct cycle trace for exisiting cycle [",
                std::to_string(new_cycle),
                "]. Most likely due to too low resolution of sc_time->clock-frequency->clock cycle conversion!");
            fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_CHECKPOINT_CREATE);
            return MuxEvent_type::CHECKPOINT_REFERENCE_RUN_ERROR;
        }
        else
        {
            cycle_count = new_cycle; // +1;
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
        if (fivpcore_.frontend().full_checkpoint_interval() ||
            (fivpcore_.frontend().get_start_checkpoint() <= cycle_count &&
             fivpcore_.frontend().get_end_checkpoint() >= cycle_count))
        {
            if (interval > 0)
            {
                if (((cycle_count) % interval) == 0)
                {
                    local_cro_ids.emplace_back(cycle_count); // new checkpoint encountered
                }
            }
            auto cro_iter = std::find(local_cro_ids.begin(), local_cro_ids.end(), cycle_count);
            if (cro_iter != local_cro_ids.end())
            {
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
                c_serialize << faulty_cpu.rtl_->vrtl_;
                c_serialize.close();

                auto *memory = fivpcore_.getMem();
                const privateMem *m_ = static_cast<const privateMem *>(memory);
                auto content = m_->getMem();
                out.open((cro_path / "memory.bin").string().c_str(), /*ios::binary |*/ ios::out);
                out.write(reinterpret_cast<const char *>(content.data()), content.size());
                out.close();

                fivp::CV32E40SCheckpointInterface interface;
                auto &if_values = interface.bytes;

                interface = fivp::CV32E40SCheckpointInterface::capture(faulty_cpu, fivpcore_.get_time<fivp::cc_t>());
                out.open((cro_path / "referenceRTL_if.bin").string().c_str());
                out.write(reinterpret_cast<const char *>(if_values.data()), if_values.size());
                out.close();
            }
        }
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
    return fivp::detail::restore_checkpoint<false>(
        fivpcore_, switch_uid, switch_status_,
        [this]
        {
            get_faulty_signals().switch_and_tandem_enable_.write(1);
            get_reference_signals().switch_and_tandem_enable_.write(1);
        },
        [this](std::filesystem::path const &cro_path)
        {
            fivp::CV32E40SCheckpointInterface interface;
            std::ifstream interface_file(cro_path / "referenceRTL_if.bin", std::ios::binary);
            if (!interface.read(interface_file))
            {
                fivp::util::logging::LOG_ERROR(
                    "CV32E40S checkpoint has an incomplete or incompatible OBI interface record; regenerate it.");
                return false;
            }

            auto &faultyRTL_cpu = get_faultyRTL_cpu();
            auto &referenceRTL_cpu = get_referenceRTL_cpu();
            VerilatedRestore c_restore;
            c_restore.open((cro_path / "referenceRTL_cpu.bin").string().c_str());
            c_restore >> faultyRTL_cpu.rtl_->vrtl_;
            c_restore.close();

            c_restore.open((cro_path / "referenceRTL_cpu.bin").string().c_str()); // need to reload again from file
            c_restore >> referenceRTL_cpu.rtl_->vrtl_;
            c_restore.close();

            std::ifstream in;
            in.open((cro_path / "memory.bin").string().c_str(), ios::in);

            std::vector<uint8_t> content(fivpcore_.getMem()->params_.size_);
            in.read(reinterpret_cast<char *>(content.data()), fivpcore_.getMem()->params_.size_);
            in.close();

            const privateMem *m_ = static_cast<const privateMem *>(fivpcore_.getMem());
            m_->setMem(content);

            interface.restore(faultyRTL_cpu, fivpcore_.get_time<fivp::cc_t>());
            interface.restore(referenceRTL_cpu, fivpcore_.get_time<fivp::cc_t>());

            // TODO: assert(faulty_and_reference_cpu_aligned() && "Faulty and Reference Cores misaligned!");
            // could be also done via the Diff API:
            auto fi = std::dynamic_pointer_cast<fivp::FaultInjector<VRTLMODAPI, VRTLMODAPI_DIFF>>(fault_injector_);

            auto faulty_target = fi->diff_api_->compare_fast(nullptr); // start with nullptr (first check) or found diff
            // target from last check (most likely diff again)
            if (faulty_target != nullptr)
            {
                std::cerr << "TransMuxer::do_switch_down(): Failed to align Faulty and "
                             "Reference core. First misaligned target encountered: "
                          << faulty_target->get_name() << std::endl;
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_CHECKPOINT_RESTORE_MISALIGN);
                return false;
            }
            return true;
        });
}
