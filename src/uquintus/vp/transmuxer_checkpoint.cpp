// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "vp/transmuxer.h"
#include "multilevel/checkpoint_restore.hpp"
#include "fivpcore.hpp"
#include "util/private_mem.hpp"
#include "verilated_save.h"
#include <fstream>
#include <limits>

namespace
{
constexpr uint64_t interface_magic = 0x3150435155494646ULL; // FFIUQCP1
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

bool TransMuxer::restore_checkpoint(const std::filesystem::path &path, bool reference_only)
{
    try
    {
        std::ifstream meta(path / "checkpoint.meta", std::ios::binary);
        if (read_word(meta) != interface_magic || read_word(meta) != 1 ||
            read_word(meta) != fivpcore_.getMem()->params_.base_addr_ ||
            read_word(meta) != fivpcore_.getMem()->params_.size_ || read_word(meta) != sc_time_stamp().value() ||
            read_word(meta) != fivpcore_.get_time<fivp::cc_t>() || read_word(meta) != fivpcore_.get_boot_addr() ||
            read_word(meta) != fivpcore_.getMem()->params_.ACCESS_TIME.value() ||
            read_word(meta) != fivpcore_.get_frequency().value())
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
