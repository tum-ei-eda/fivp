// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "vp/transmuxer.h"
#include "fivpcore.hpp"
#include "multilevel/fault_injector.hpp"
#include "multilevel/mask_reference.hpp"
#include "util/private_mem.hpp"
#include "util/logging.hpp"
#include "Vuquintus_vrtlmod_diffapi.hpp"
#include <boost/functional/hash.hpp>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>

#if defined(DHASH_ENABLED)
#include "dhash/dhash_client.hpp"
#endif

namespace
{
using Triplet = vrtlfi::td::UniqueElementTriplet;

std::vector<uint8_t> read_memory(const std::filesystem::path &path, size_t size)
{
    std::ifstream stream(path, std::ios::binary);
    std::vector<uint8_t> result(size);
    if (!stream || !stream.read(reinterpret_cast<char *>(result.data()), result.size()) ||
        stream.peek() != std::char_traits<char>::eof())
        throw std::runtime_error("Invalid Uquintus checkpoint memory: " + path.string());
    return result;
}

// RAM uses architectural addresses as the pair of 16-bit IDs. These synthetic
// addresses name the saved bus state, outside the supported 1 MiB RAM region.
constexpr uint64_t interface_base = 0xffff0000ULL;

void append_difference(std::vector<Triplet> &diff, uint64_t address, uint64_t value)
{
    if (address > std::numeric_limits<uint32_t>::max())
        throw std::runtime_error("Uquintus system differences require 32-bit addresses");
    if (value)
        diff.push_back({ static_cast<uint16_t>(address), static_cast<uint16_t>(address >> 16), value });
}

MuxEvent_type runtime_result(const fivp::FIVPCore &core)
{
    const auto reason = core.check_runtime_exit();
    if (reason == +RuntimeExitManager_type::BREAK_EXIT_CONDITION_MET)
        return MuxEvent_type::CONVERGE_TERMINATE_EXIT;
    if (reason == +RuntimeExitManager_type::BREAK_TIME_OUT)
        return MuxEvent_type::CONVERGE_TERMINATE_TIMEOUT;
    return MuxEvent_type::CONVERGE_RTL;
}
} // namespace

int TransMuxer::memcmp_sim_vs_checkpoint(const std::filesystem::path &path) const
{
    if (peripheral_access_seen_)
        return -1;
    const auto &memory = static_cast<const privateMem *>(fivpcore_.getMem())->getMem();
    const auto reference = read_memory(path / "memory.bin", memory.size());
    if (memory != reference || current_interface_state() != checkpoint_interface_state(path))
        return 1;
    return 0;
}

std::vector<Triplet> TransMuxer::generate_system_hashes() const
{
    const auto &memory = static_cast<const privateMem *>(fivpcore_.getMem())->getMem();
    size_t hash = boost::hash_range(memory.begin(), memory.end());
    const auto interface = current_interface_state();
    boost::hash_range(hash, interface.begin(), interface.end());
    boost::hash_combine(hash, peripheral_access_seen_);
    return { { std::numeric_limits<uint16_t>::max(), 0, hash } };
}

void TransMuxer::register_checkpoint_hash(uint64_t cycle)
{
#if defined(DHASH_ENABLED)
    const auto &frontend = fivpcore_.frontend();
    if (frontend.get_dhash_host_address().empty())
        return;
    if (peripheral_access_seen_)
        throw std::runtime_error("Cannot register uncaptured Uquintus peripheral state");
    boost::asio::io_context io;
    dhash::TCP_Client client(io, frontend.get_dhash_host_address(), std::to_string(frontend.get_dhash_host_port()));
    client.start();
    const auto zero = fivp::hash_mro(cycle, {});
    dhash::Request request;
    request.type_ = dhash::Request::type_t::CHECK_MODIFY_MRO;
    request.payload_ = { .sim_sys_hash_ = zero,
                         .sim_vrtl_hash_ = zero,
                         .sim_current_cycle_ = cycle,
                         .sim_exp_nmb_ = frontend.get_experiment_uid() };
    const auto response = client.try_mro_blocking(request);
    if (response.type_ != dhash::Response::type_t::NOT_FOUND && response.type_ != dhash::Response::type_t::FOUND)
        throw std::runtime_error("Dhash rejected Uquintus reference checkpoint");
    // A baseline record must remain associated with this reference, never a
    // previous unrelated campaign accidentally pointed at the same cache.
    if (response.type_ == dhash::Response::type_t::FOUND &&
        response.payload_.match_exp_nmb_ != frontend.get_experiment_uid())
        throw std::runtime_error("Uquintus reference hash belongs to another Dhash experiment");
#endif
}

#if defined(SYS_DIFF)
std::vector<Triplet> TransMuxer::generate_system_diff(const std::filesystem::path &path)
{
    // Unknown peripheral state must never become a reusable equivalence key.
    // The caller falls back to completion on RTL after any non-RAM access.
    if (peripheral_access_seen_)
        throw std::runtime_error("Cannot compare uncaptured Uquintus peripheral state");
    const auto &memory = static_cast<const privateMem *>(fivpcore_.getMem())->getMem();
    const auto reference = read_memory(path / "memory.bin", memory.size());
    const auto base = fivpcore_.getMem()->params_.base_addr_;
    if (base >= interface_base || memory.size() > interface_base - base)
        throw std::runtime_error("Uquintus RAM overlaps reserved interface difference IDs");
    std::vector<Triplet> result;
    for (size_t offset = 0; offset < memory.size(); offset += sizeof(uint64_t))
    {
        uint64_t difference = 0;
        // No unaligned loads or reads beyond a final partial word. Explicit
        // little-endian packing also makes the saved difference stable.
        for (size_t byte = 0; byte < sizeof(uint64_t) && offset + byte < memory.size(); ++byte)
            difference |= uint64_t(memory[offset + byte] ^ reference[offset + byte]) << (8 * byte);
        append_difference(result, base + offset, difference);
    }
    const auto interface = current_interface_state();
    const auto saved_interface = checkpoint_interface_state(path);
    if (interface.size() != saved_interface.size())
        throw std::runtime_error("Uquintus checkpoint interface layout differs");
    for (size_t i = 0; i < interface.size(); ++i)
        append_difference(result, interface_base + sizeof(uint64_t) * i, interface[i] ^ saved_interface[i]);
    return result;
}
#endif

MuxEvent_type TransMuxer::do_test_converge()
{
    // Uquintus has no ISS switch-up or live tandem cooldown. Checkpoint
    // masking/equivalence is the separate static stage below.
    return MuxEvent_type::CONVERGE_RTL;
}

MuxEvent_type TransMuxer::do_checkpoint_restore_object_maskcheck_converge()
{
#if !defined(DHASH_ENABLED) || !defined(SYS_DIFF)
    return MuxEvent_type::CONVERGE_RTL;
#else
    if (fivpcore_.frontend().get_force_converge_rtl() || peripheral_access_seen_)
        return MuxEvent_type::CONVERGE_RTL;
    fivpcore_.set_simulation_event_flag(SimulationEventFlags::ENTERED_SECOND_STAGE_COOLDOWN);
    // This freezes reference execution and clears replay bookkeeping, while
    // the faulty core continues to use the actual shared SoC.
    prepare_finish_rtl();
    auto fi = std::dynamic_pointer_cast<fivp::FaultInjector<VRTLMODAPI, VRTLMODAPI_DIFF>>(fault_injector_);
    if (!fi)
        return MuxEvent_type::CONVERGE_ERROR;
    const auto &frontend = fivpcore_.frontend();
    const auto experiment = frontend.get_experiment_uid();
    boost::asio::io_context io;
    dhash::TCP_Client client(io, frontend.get_dhash_host_address(), std::to_string(frontend.get_dhash_host_port()));
    const bool use_dhash = !frontend.get_dhash_host_address().empty();
    try
    {
        if (use_dhash)
            client.start();
        // The saved RTL and bridge states refer to the same settled falling
        // edge. Advance by absolute cycle IDs, never by an inferred offset.
        // Unlike the older CV32 path, there is no extra posedge during restore.
        for (const auto &[cycle, path] : fivpcore_.get_legal_cro_ids())
        {
            if (cycle < fivpcore_.get_time<fivp::cc_t>())
                continue;
            if (fivpcore_.check_runtime_exit() != +RuntimeExitManager_type::CONTINUE)
                return runtime_result(fivpcore_);
            while (fivpcore_.get_time<fivp::cc_t>() < cycle)
            {
                advance_simulation();
                if (fivpcore_.check_runtime_exit() != +RuntimeExitManager_type::CONTINUE)
                    return runtime_result(fivpcore_);
            }
            // Any peripheral access makes future effects depend on state that
            // is not captured here. Finish normally without querying Dhash.
            if (peripheral_access_seen_)
                return MuxEvent_type::CONVERGE_RTL;
            if (do_restore_refcore_from_checkpoint(path) != 0)
            {
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_CHECKPOINT_RESTORE_UNKNOWN);
                return MuxEvent_type::CONVERGE_ERROR;
            }
            fi->diff_api_->diff_target_dictionaries();
            const auto rtl_diff = fi->diff_api_->gen_nz_triplet_vec();
            const auto sys_diff = generate_system_diff(path);
            // CMSK checks the actual differences, without relying on hash
            // equality. A matched reference needs no lookup of a faulty run.
            if (rtl_diff.empty() && sys_diff.empty())
                return MuxEvent_type::CONVERGE_REFERENCE;
            if (!use_dhash)
                continue;

            const auto rtl_hash = fivp::hash_mro(cycle, rtl_diff);
            const auto sys_hash = fivp::hash_mro(cycle, sys_diff);
            dhash::Request request;
#if defined(STATIC_COOLDOWN_DISABLE_DIFF_CONVERGE)
            request.type_ = dhash::Request::type_t::CHECK_RO;
#else
            request.type_ = dhash::Request::type_t::CHECK_MODIFY_MRO;
#endif
            request.payload_ = { .sim_sys_hash_ = sys_hash,
                                 .sim_vrtl_hash_ = rtl_hash,
                                 .sim_current_cycle_ = cycle,
                                 .sim_exp_nmb_ = experiment };
            const auto response = client.try_mro_blocking(request);
            switch (response.type_)
            {
            case dhash::Response::type_t::FOUND:
                if (response.payload_.match_exp_nmb_ != experiment)
                {
                    dhash_hit_request_ = request;
                    dhash_hit_response_ = response;
                    return MuxEvent_type::CONVERGE_DHASH_HIT;
                }
                break;
            case dhash::Response::type_t::NOT_FOUND:
                if (write_diff(cycle, fi->get_original_target_id(), fi->get_original_injection_bit(),
                               fi->get_original_injection_cycle(), rtl_hash, sys_hash, rtl_diff, sys_diff) != 0)
                {
                    fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_SIMULATION_DATA_CORRUPTED);
                    return MuxEvent_type::CONVERGE_ERROR;
                }
                break;
            case dhash::Response::type_t::MISMATCHING_ID:
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_DHASH_RESPONSE_VERIFICATION);
                return MuxEvent_type::CONVERGE_ERROR;
            case dhash::Response::type_t::TIMEOUT:
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_DHASH_SERVER_TIMEOUT);
                return MuxEvent_type::CONVERGE_ERROR;
            default:
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_DHASH_REQUEST_INVALID);
                return MuxEvent_type::CONVERGE_ERROR;
            }
        }
    }
    catch (const std::exception &error)
    {
        fivp::util::logging::LOG_ERROR("Uquintus checkpoint equivalence failed: ", error.what());
        fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_SIMULATION_DATA_CORRUPTED);
        return MuxEvent_type::CONVERGE_ERROR;
    }
    return runtime_result(fivpcore_);
#endif
}
