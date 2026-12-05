// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "vp/transmuxer.h"
#include "multilevel/checkpoint_restore.hpp"
#include "fivpcore.hpp"
#include "util/private_mem.hpp"
#include "util/h5_helper.hpp"
#include "verilated_save.h"
#include "Vuquintus_vrtlmod_diffapi.hpp"
#include <fstream>
#include <limits>
#include <random>

namespace
{
constexpr uint64_t interface_magic = 0x3150435155494646ULL; // FFIUQCP1
constexpr uint64_t eos_magic = 0x31534f4555514946ULL;
struct EosRecord
{
    uint64_t version = 1;
    uint64_t kind = 2;   // 1: reference image, 2: terminal comparison
    uint64_t status = 3; // 1: complete, 2: peripherals, 3: missing baseline, 4: error
    uint64_t phase = 1;  // FIVPCore::final(), before the terminal epilogues
    uint64_t final_cc = 0;
    uint64_t reference_cc = 0;
    uint64_t final_pc = 0;
    uint64_t reference_pc = 0;
    uint64_t reference_id = 0;
    uint64_t rtl_diff_count = 0;
    uint64_t system_diff_count = 0;
};

bool write_eos_record(const fivp::FIVPCore &core, const EosRecord &record)
{
    try
    {
        fivp::util::H5_DatasetHelper<EosRecord> writer(core.frontend().get_h5_out_file(),
                                                       core.frontend().get_h5_out_group(), "eos");
        writer.init_base_element_type(
            [](H5::CompType &type)
            {
                for (const auto &[name, offset] :
                     { std::pair<const char *, size_t>{ "version", HOFFSET(EosRecord, version) },
                       { "kind", HOFFSET(EosRecord, kind) },
                       { "status", HOFFSET(EosRecord, status) },
                       { "phase", HOFFSET(EosRecord, phase) },
                       { "final_cc", HOFFSET(EosRecord, final_cc) },
                       { "reference_cc", HOFFSET(EosRecord, reference_cc) },
                       { "final_pc", HOFFSET(EosRecord, final_pc) },
                       { "reference_pc", HOFFSET(EosRecord, reference_pc) },
                       { "reference_id", HOFFSET(EosRecord, reference_id) },
                       { "rtl_diff_count", HOFFSET(EosRecord, rtl_diff_count) },
                       { "system_diff_count", HOFFSET(EosRecord, system_diff_count) } })
                    type.insertMember(name, offset, H5::PredType::NATIVE_UINT64);
                return 0;
            });
        return writer.write(record) == 0 && writer.flush() == 0;
    }
    catch (const H5::Exception &error)
    {
        fivp::util::logging::LOG_ERROR("Uquintus terminal evidence write: ", error.getDetailMsg());
        return false;
    }
    catch (const std::exception &error)
    {
        fivp::util::logging::LOG_ERROR("Uquintus terminal evidence write: ", error.what());
        return false;
    }
}
void write_word(std::ostream &out, uint64_t value)
{
    for (unsigned byte = 0; byte < 8; ++byte)
        out.put(static_cast<char>(value >> (8 * byte)));
    if (!out)
        throw std::runtime_error("Cannot write Uquintus checkpoint");
}
uint64_t read_word(std::istream &in)
{
    uint64_t value = 0;
    for (unsigned byte = 0; byte < 8; ++byte)
    {
        int next = in.get();
        if (next == EOF)
            throw std::runtime_error("Truncated Uquintus checkpoint");
        value |= uint64_t(static_cast<unsigned char>(next)) << (8 * byte);
    }
    return value;
}
void require_end(std::istream &in)
{
    if (in.peek() != EOF)
        throw std::runtime_error("Unexpected trailing Uquintus checkpoint bytes");
}
std::vector<uint64_t> read_interface(std::istream &in)
{
    std::vector<uint64_t> values(18);
    for (auto &value : values)
        value = read_word(in);
    return values;
}
void settle()
{
    // The falling edge, the RTL outputs, and the bridge's combinational grant
    // propagate through separate delta cycles. Capture one coherent boundary.
    for (unsigned i = 0; i < 5; ++i)
        sc_core::wait(sc_core::SC_ZERO_TIME);
}
} // namespace

std::vector<uint64_t> TransMuxer::current_interface_state() const
{
    return dynamic_cast<RTLCPU *>(cpus_.at(FAULTY_RTL_CPU_NAME).get())->interface_state();
}

std::vector<uint64_t> TransMuxer::checkpoint_interface_state(const std::filesystem::path &path) const
{
    std::ifstream in(path / "referenceRTL_if.bin", std::ios::binary);
    if (read_word(in) != interface_magic || read_word(in) != 1)
        throw std::runtime_error("Incompatible Uquintus checkpoint interface");
    return read_interface(in);
}

void TransMuxer::save_checkpoint(const std::filesystem::path &path)
{
    if (peripheral_access_seen_)
        throw std::runtime_error("Cannot checkpoint after peripheral accesses: peripheral serialization unavailable");
    std::filesystem::create_directories(path);
    // Save both replicas and their independent accepted responses at the same
    // edge. A pending store is already in memory.bin and must not be issued again.
    const auto faulty = get_faultyRTL_cpu().interface_state();
    const auto reference = get_referenceRTL_cpu().interface_state();
    for (auto entry : { std::pair<RTLCPU *, const char *>{ &get_faultyRTL_cpu(), "referenceRTL_cpu.bin" },
                        { &get_referenceRTL_cpu(), "referenceRTL_replay_cpu.bin" } })
    {
        VerilatedSave out;
        out.open((path / entry.second).string().c_str());
        if (!out.isOpen())
            throw std::runtime_error("Cannot open RTL checkpoint");
        out << entry.first->rtl_->vrtl_;
        out.close();
    }
    const auto &memory = static_cast<const privateMem *>(fivpcore_.getMem())->getMem();
    std::ofstream mem(path / "memory.bin", std::ios::binary);
    mem.write(reinterpret_cast<const char *>(memory.data()), memory.size());
    if (!mem)
        throw std::runtime_error("Cannot write checkpoint RAM");
    std::ofstream out(path / "referenceRTL_if.bin", std::ios::binary);
    write_word(out, interface_magic);
    write_word(out, 1);
    for (const auto &state : { faulty, reference })
        for (const auto value : state)
            write_word(out, value);
    for (const auto &responses : reference_responses_)
    {
        write_word(out, responses.size());
        for (const auto &response : responses)
        {
            write_word(out, response.address);
            write_word(out, static_cast<uint64_t>(response.command));
            write_word(out, response.streaming_width);
            write_word(out, static_cast<int64_t>(response.status));
            write_word(out, response.ready > sc_time_stamp() ? (response.ready - sc_time_stamp()).value() : 0);
            for (const auto &bytes : { response.data, response.byte_enable })
            {
                write_word(out, bytes.size());
                for (const auto value : bytes)
                    write_word(out, value);
            }
        }
    }
    auto hashes = generate_system_hashes();
    std::ofstream sys(path / "syshashes.bin", std::ios::binary);
    sys.write(reinterpret_cast<const char *>(hashes.data()), hashes.size() * sizeof(hashes[0]));
    if (!sys)
        throw std::runtime_error("Cannot write checkpoint system hashes");
#if defined(DHASH_ENABLED) && defined(DYNAMIC_SYSHASH_ENABLED)
    std::ofstream dyn(path / "dyn_syshash.bin", std::ios::binary);
    dyn.write(reinterpret_cast<const char *>(&dyn_syshash_), sizeof(dyn_syshash_));
    if (!dyn)
        throw std::runtime_error("Cannot write checkpoint dynamic hash");
#endif
    // Written last: a partial image never has a valid manifest. Verilator's own
    // model checksum additionally rejects a different generated RTL model.
    std::ofstream meta(path / "checkpoint.meta", std::ios::binary);
    write_word(meta, interface_magic);
    write_word(meta, 1);
    write_word(meta, fivpcore_.getMem()->params_.base_addr_);
    write_word(meta, memory.size());
    write_word(meta, sc_time_stamp().value());
    write_word(meta, fivpcore_.get_time<fivp::cc_t>());
    write_word(meta, fivpcore_.get_boot_addr());
    write_word(meta, fivpcore_.getMem()->params_.ACCESS_TIME.value());
    write_word(meta, fivpcore_.get_frequency().value());
}

bool TransMuxer::restore_checkpoint(const std::filesystem::path &path, bool reference_only,
                                    const uint64_t *terminal_reference_cycle)
{
    try
    {
        std::ifstream meta(path / "checkpoint.meta", std::ios::binary);
        std::array<uint64_t, 9> metadata;
        for (auto &word : metadata)
            word = read_word(meta);
        if (metadata[0] != interface_magic || metadata[1] != 1 ||
            metadata[2] != fivpcore_.getMem()->params_.base_addr_ || metadata[3] != fivpcore_.getMem()->params_.size_ ||
            (!terminal_reference_cycle &&
             (metadata[4] != sc_time_stamp().value() || metadata[5] != fivpcore_.get_time<fivp::cc_t>())) ||
            (terminal_reference_cycle && (!reference_only || metadata[5] != *terminal_reference_cycle)) ||
            metadata[6] != fivpcore_.get_boot_addr() ||
            metadata[7] != fivpcore_.getMem()->params_.ACCESS_TIME.value() ||
            metadata[8] != fivpcore_.get_frequency().value())
            throw std::runtime_error("Incompatible Uquintus checkpoint platform or clock boundary");
        require_end(meta);
        std::ifstream in(path / "referenceRTL_if.bin", std::ios::binary);
        if (read_word(in) != interface_magic || read_word(in) != 1)
            throw std::runtime_error("Incompatible Uquintus checkpoint interface");
        const auto faulty = read_interface(in);
        const auto reference = read_interface(in);
        decltype(reference_responses_) responses;
        for (auto &stream : responses)
        {
            const auto count = read_word(in);
            if (count > 2)
                throw std::runtime_error("Invalid outstanding checkpoint responses");
            for (uint64_t i = 0; i < count; ++i)
            {
                Response response;
                response.address = read_word(in);
                const auto command = read_word(in);
                response.streaming_width = read_word(in);
                const auto status = static_cast<int64_t>(read_word(in));
                if (command > 2 || status < -5 || status > 1 || response.streaming_width > 4)
                    throw std::runtime_error("Invalid checkpoint response metadata");
                response.command = static_cast<tlm::tlm_command>(command);
                response.status = static_cast<tlm::tlm_response_status>(status);
                response.ready = sc_time_stamp() + sc_time::from_value(read_word(in));
                for (auto *bytes : { &response.data, &response.byte_enable })
                {
                    const auto size = read_word(in);
                    if (size > 4)
                        throw std::runtime_error("Invalid checkpoint response size");
                    for (uint64_t b = 0; b < size; ++b)
                    {
                        auto value = read_word(in);
                        if (value > 255)
                            throw std::runtime_error("Invalid checkpoint response byte");
                        bytes->push_back(value);
                    }
                }
                stream.push_back(std::move(response));
            }
        }
        require_end(in);
        auto restore_cpu = [&](RTLCPU &cpu, const char *file)
        {
            if (!std::filesystem::is_regular_file(path / file) || std::filesystem::file_size(path / file) < 32)
                throw std::runtime_error("Missing or truncated RTL checkpoint");
            VerilatedRestore restore;
            restore.open((path / file).string().c_str());
            if (!restore.isOpen())
                throw std::runtime_error("Cannot open RTL checkpoint");
            restore >> cpu.rtl_->vrtl_;
            restore.close();
        };
        if (reference_only)
        {
            restore_cpu(get_referenceRTL_cpu(), "referenceRTL_cpu.bin");
            get_referenceRTL_cpu().restore_interface(faulty);
        }
        else
        {
            const auto size = fivpcore_.getMem()->params_.size_;
            if (std::filesystem::file_size(path / "memory.bin") != size)
                throw std::runtime_error("Checkpoint RAM size mismatch");
            std::vector<uint8_t> memory(size);
            std::ifstream mem(path / "memory.bin", std::ios::binary);
            mem.read(reinterpret_cast<char *>(memory.data()), size);
            if (!mem)
                throw std::runtime_error("Cannot read checkpoint RAM");
            restore_cpu(get_faultyRTL_cpu(), "referenceRTL_cpu.bin");
            restore_cpu(get_referenceRTL_cpu(), "referenceRTL_replay_cpu.bin");
            static_cast<const privateMem *>(fivpcore_.getMem())->setMem(memory);
            reference_responses_ = std::move(responses);
            systeminterface_faulty_and_reference_aligned_ = true;
            peripheral_access_seen_ = false;
            get_faultyRTL_cpu().restore_interface(faulty);
            get_referenceRTL_cpu().restore_interface(reference);
#if defined(DHASH_ENABLED) && defined(DYNAMIC_SYSHASH_ENABLED)
            if (std::filesystem::file_size(path / "dyn_syshash.bin") != sizeof(dyn_syshash_))
                throw std::runtime_error("Checkpoint dynamic hash size mismatch");
            std::ifstream dyn(path / "dyn_syshash.bin", std::ios::binary);
            dyn.read(reinterpret_cast<char *>(&dyn_syshash_), sizeof(dyn_syshash_));
            if (!dyn)
                throw std::runtime_error("Cannot restore checkpoint dynamic hash");
#endif
            response_available_.notify(SC_ZERO_TIME);
        }
        settle();
        return true;
    }
    catch (const std::exception &error)
    {
        fivp::util::logging::LOG_ERROR("Uquintus checkpoint restore: ", error.what());
        return false;
    }
}

MuxEvent_type TransMuxer::do_switch_down_checkpoint(fivp::uid_entry_t uid)
{
    return fivp::detail::restore_checkpoint<true>(
        fivpcore_, uid, switch_status_,
        [this]
        {
            get_faulty_signals().switch_and_tandem_enable_.write(true);
            get_reference_signals().switch_and_tandem_enable_.write(true);
        },
        [this](const auto &path)
        {
            if (!restore_checkpoint(path, false))
                return false;
            // The image is at a falling edge. The shared runtime starts its
            // next clock_spin() with a rising edge; retain the remaining half
            // cycle so restoration cannot advance the CPU or fault clock early.
            wait(fivpcore_.get_frequency() / 2);
            return true;
        });
}

int TransMuxer::do_restore_refcore_from_checkpoint(const std::filesystem::path &path)
{
    settle();
    return restore_checkpoint(path, true) ? 0 : -1;
}

bool TransMuxer::capture_terminal_state()
{
    if (fivpcore_.frontend().get_checkpoint_segment())
    {
        // The EOS anchor keeps both replicas running, just like clean reference
        // creation, and captures at this exact finalization phase.
        if (fivpcore_.frontend().get_checkpoint_segment() == std::numeric_limits<unsigned long>::max())
        {
            try
            {
                settle();
                const auto output = fivpcore_.frontend().get_output_directory();
                if (std::filesystem::exists(output / "checkpoint-segment"))
                    throw std::runtime_error("Refusing to overwrite EOS segment capture");
                save_checkpoint(output / "checkpoint-segment");
                std::ofstream marker(output / "checkpoint-segment.json");
                marker << "{\"schema_version\":1,\"phase\":\"eos_v1\",\"start_cycle\":"
                       << switch_system_->switch_uid_.uid_ << ",\"end_cycle\":" << fivpcore_.get_time<fivp::cc_t>()
                       << "}\n";
                marker.close();
                return bool(marker);
            }
            catch (const std::exception &error)
            {
                fivp::util::logging::LOG_ERROR("Uquintus checkpoint EOS anchor: ", error.what());
                return false;
            }
        }
        return true; // An intermediate snapshot is not terminal EOS evidence.
    }
#if !defined(EOS_DIFF) || !defined(SYS_DIFF)
    return true;
#else
    const auto flags = fivpcore_.get_simulation_event_flags();
    if (static_cast<int64_t>(flags) < 0 ||
        (flags & (+SimulationEventFlags::FINISHED_MASKED | +SimulationEventFlags::FINISHED_DIFF_MASKED |
                  +SimulationEventFlags::FINISHED_DHASH_HIT | +SimulationEventFlags::FINISHED_ISS)))
        return true; // These captures inherit an outcome or lack a valid terminal RTL state.

    const auto &frontend = fivpcore_.frontend();
    if (frontend.get_out_type() != +Output_type::HDF5)
        return true; // Terminal evidence uses the HDF5 capture format.
    const bool reference = frontend.get_reference_run_active() && frontend.get_boot_mode() == +Boot_type::CHECKPOINT;
    EosRecord record;
    record.kind = reference ? 1 : 2;
    record.final_cc = fivpcore_.get_time<fivp::cc_t>();
    record.final_pc = vrtl_core_.IP.read();
    bool success = true;
    try
    {
        // Finish all pending delta updates at this terminal phase. In
        // particular, do not advance the global clock to the clean EOS cycle.
        settle();
        record.final_pc = vrtl_core_.IP.read();
        std::filesystem::path root(frontend.get_cro_path());
        // Restored experiments may name cro/<cycle> rather than the CRO root.
        // EOS belongs to the reference set, not to the selected restart image.
        if (!reference && !root.empty() && std::filesystem::is_regular_file(root / "checkpoint.meta"))
            root = root.parent_path();
        const auto path = root / "eos";
        if (peripheral_access_seen_)
        {
            record.status = 2; // Peripheral serialization is not implemented.
        }
        else if (reference)
        {
            if (root.empty() || std::filesystem::exists(path))
                throw std::runtime_error("Missing EOS output path or refusing to overwrite an EOS checkpoint");
            save_checkpoint(path);
            std::random_device entropy;
            do
            {
                record.reference_id = (uint64_t(entropy()) << 32) | uint64_t(entropy());
            } while (record.reference_id == 0);
            record.reference_cc = record.final_cc;
            record.reference_pc = record.final_pc;
            // A separate image is captured at the final hook, not at the
            // earlier numeric checkpoint made by the simulation thread.
            std::ofstream marker(path / "eos.meta", std::ios::binary);
            for (const auto word : { eos_magic, record.version, record.phase, record.reference_cc, record.reference_pc,
                                     record.reference_id })
                write_word(marker, word);
            marker.close();
            if (!marker)
                throw std::runtime_error("Cannot finish Uquintus EOS marker");
            record.status = 1;
        }
        else if (!root.empty() && std::filesystem::exists(path / "eos.meta"))
        {
            std::ifstream marker(path / "eos.meta", std::ios::binary);
            if (read_word(marker) != eos_magic || read_word(marker) != record.version ||
                read_word(marker) != record.phase)
                throw std::runtime_error("Incompatible Uquintus EOS marker");
            record.reference_cc = read_word(marker);
            record.reference_pc = read_word(marker);
            record.reference_id = read_word(marker);
            require_end(marker);
            if (record.reference_id == 0)
                throw std::runtime_error("Invalid Uquintus EOS reference ID");

            // Only the reference replica is loaded. Its clock must already be
            // low before restoring the image; the faulty CPU, RAM and time are
            // left untouched. The dedicated comparison mode relaxes only the
            // cycle/time match, retaining platform and model validation.
            prepare_finish_rtl();
            settle();
            if (get_reference_signals().clk_.read())
                throw std::runtime_error("Reference clock is not frozen for terminal comparison");
            if (!restore_checkpoint(path, true, &record.reference_cc) ||
                vrtl_ref_core_.IP.read() != record.reference_pc)
                throw std::runtime_error("Invalid Uquintus EOS checkpoint");
            auto fi = std::dynamic_pointer_cast<fivp::FaultInjector<VRTLMODAPI, VRTLMODAPI_DIFF>>(fault_injector_);
            if (!fi || !fi->diff_api_)
                throw std::runtime_error("Missing Uquintus terminal RTL comparison interface");
            fi->diff_api_->diff_target_dictionaries();
            record.rtl_diff_count = fi->diff_api_->gen_nz_triplet_vec().size();
            record.system_diff_count = generate_system_diff(path).size();
            record.status = 1;
        }
        // No marked baseline is ordinary incomplete evidence, including older
        // checkpoint sets. Absence must never be confused with an empty diff.
    }
    catch (const std::exception &error)
    {
        record.status = 4;
        success = false;
        fivp::util::logging::LOG_ERROR("Uquintus terminal comparison: ", error.what());
    }
    return write_eos_record(fivpcore_, record) && success;
#endif
}

MuxEvent_type TransMuxer::do_construct_cros(const std::list<unsigned long> &ids)
{
    try
    {
        if (sc_time_stamp() != SC_ZERO_TIME)
            throw std::runtime_error("Checkpoint reference run must begin at time zero");
        std::filesystem::path root(fivpcore_.frontend().get_cro_path());
        std::filesystem::create_directories(root);
        std::ofstream pcs(root / "pc.bin", std::ios::binary);
        if (!pcs)
            throw std::runtime_error("Cannot open checkpoint PC trace");
        get_faulty_signals().switch_and_tandem_enable_.write(true);
        get_reference_signals().switch_and_tandem_enable_.write(true);
        switch_status_ = SwitchStatus::rtl_ref_active;
        std::map<unsigned long, unsigned long> occurrences;
        const auto &frontend = fivpcore_.frontend();
        const auto interval = frontend.get_checkpoint_interval();
        while (!fivpcore_.done())
        {
            if (!wait_event_syncedfivp(clk_i_.negedge_event()))
                break;
            settle();
            if (rst_i_.read())
                continue;
            const auto cycle = fivpcore_.get_time<fivp::cc_t>();
            const auto pc = vrtl_core_.IP.read();
            fivp::uid_data_t uid{ cycle, pc, ++occurrences[pc],
                                  static_cast<uint64_t>(sc_time_stamp() / sc_time(1, SC_PS)) };
            pcs.write(reinterpret_cast<const char *>(&uid), sizeof(uid));
            if (!pcs)
                throw std::runtime_error("Cannot write checkpoint PC trace");
            const bool exit = fivpcore_.check_runtime_exit() != +RuntimeExitManager_type::CONTINUE;
            const bool in_range = frontend.full_checkpoint_interval() ||
                                  (frontend.get_start_checkpoint() <= cycle && cycle <= frontend.get_end_checkpoint());
            if ((in_range &&
                 ((interval > 0 && cycle % interval == 0) || std::find(ids.begin(), ids.end(), cycle) != ids.end())) ||
                exit)
            {
                const auto path = root / std::to_string(cycle);
                if (std::filesystem::exists(path))
                    throw std::runtime_error("Refusing to overwrite an existing checkpoint");
                save_checkpoint(path);
                register_checkpoint_hash(cycle);
            }
            if (exit)
                break;
        }
        fivpcore_.set_simulation_event_flag(SimulationEventFlags::CHECKPOINT_CREATE_SUCCESSFUL);
        return MuxEvent_type::CHECKPOINT_REFERENCE_RUN_DONE;
    }
    catch (const std::exception &error)
    {
        fivp::util::logging::LOG_ERROR("Uquintus checkpoint creation: ", error.what());
        fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_CHECKPOINT_CREATE);
        return MuxEvent_type::CHECKPOINT_REFERENCE_RUN_ERROR;
    }
}

// Dedicated no-fault path. Keep both replicas and response replay running as in
// reference creation; never enter FI cooldown or query a Dhash cache.
void TransMuxer::run_checkpoint_segment()
{
    const auto &frontend = fivpcore_.frontend();
    auto &uid = switch_system_->switch_uid_;
    const uint64_t stop = frontend.get_checkpoint_segment();
    try
    {
        const auto input = std::filesystem::path(frontend.get_cro_path());
        if (std::filesystem::is_regular_file(input / "checkpoint.meta"))
        {
            std::ifstream meta(input / "checkpoint.meta", std::ios::binary);
            std::array<uint64_t, 9> words;
            for (auto &word : words)
                word = read_word(meta);
            require_end(meta);
            if (words[0] != interface_magic || words[1] != 1 || input.filename() != std::to_string(words[5]))
                throw std::runtime_error("Invalid segment restart metadata or directory");
            uid.uid_ = words[5];
            uid.time_ps_ = sc_time::from_value(words[4]) / sc_time(1, SC_PS);
        }
        if (sc_time_stamp() != SC_ZERO_TIME || stop < uid.uid_)
            throw std::runtime_error("Invalid checkpoint segment bounds or initial time");
        const auto output = frontend.get_output_directory() / "checkpoint-segment";
        if (std::filesystem::exists(output))
            throw std::runtime_error("Refusing to overwrite a checkpoint segment capture");
        switch_status_ = SwitchStatus::fast_forward_checkpoint;
        get_faulty_signals().switch_and_tandem_enable_.write(true);
        get_reference_signals().switch_and_tandem_enable_.write(true);
        if (uid.uid_)
        {
            wait(uid.time_ps_, SC_PS);
            auto root = std::filesystem::path(frontend.get_cro_path());
            if (!std::filesystem::exists(root / "pc.bin"))
                root = root.parent_path();
            if (!restore_checkpoint(root / std::to_string(uid.uid_), false))
                throw std::runtime_error("Checkpoint segment restore failed");
            fivpcore_.set_simulation_event_flag(SimulationEventFlags::CHECKPOINT_RESTORE_SUCCESSFUL);
        }
        // Stored checkpoints are at a falling edge. The runtime starts with a
        // rising edge, so retain the remaining half-period before resuming it.
        // Round-trip probes capture the original edge without advancing time.
        if (uid.uid_ && stop != uid.uid_)
            wait(fivpcore_.get_frequency() / 2);
        fivpcore_.mux_event_notify(MuxEvent_type::CHECKPOINT_REFERENCE_RUN_START);
        switch_status_ = SwitchStatus::rtl_ref_active;
        // A zero-length segment checks restore/serialize round-trip fidelity at
        // the saved falling edge. Otherwise the next rising edge resumes RTL.
        if (stop != uid.uid_)
        {
            do
            {
                if (!wait_event_syncedfivp(clk_i_.negedge_event()))
                    throw std::runtime_error("Checkpoint segment interrupted before its boundary");
                settle();
                if (fivpcore_.get_time<fivp::cc_t>() >= stop)
                    break;
                if (fivpcore_.done())
                {
                    if (stop == std::numeric_limits<unsigned long>::max())
                        return; // Normal finalization captures the EOS anchor.
                    throw std::runtime_error("Program terminated before checkpoint segment boundary");
                }
            } while (true);
        }
        if (rst_i_.read() || fivpcore_.get_time<fivp::cc_t>() != stop)
            throw std::runtime_error("Checkpoint segment missed its settled boundary");
        save_checkpoint(output);
        std::ofstream marker(frontend.get_output_directory() / "checkpoint-segment.json");
        marker << "{\"schema_version\":1,\"phase\":\"settled_falling_edge_v1\",\"start_cycle\":" << uid.uid_
               << ",\"end_cycle\":" << stop << "}\n";
        marker.close();
        if (!marker)
            throw std::runtime_error("Cannot write checkpoint segment marker");
        fivpcore_.set_simulation_event_flag(SimulationEventFlags::CHECKPOINT_SEGMENT_CAPTURED);
    }
    catch (const std::exception &error)
    {
        fivp::util::logging::LOG_ERROR("Uquintus checkpoint segment: ", error.what());
        fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_CHECKPOINT_RESTORE_UNKNOWN);
    }
    // Reuse the runtime's coordinated stop request to wake its state machine.
    // FIVPCore labels this dedicated mode separately from TLM-triggered stops.
    const_cast<fivp::FIVPCore &>(fivpcore_).request_tlm_termination();
}
