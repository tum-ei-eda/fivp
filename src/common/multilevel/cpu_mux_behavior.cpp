// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cpu_mux_behavior.cpp
/// @date 2023-05-24
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "multilevel/cpu_mux_behavior.hpp"
#include "fivpcore.hpp"

#include "util/logging.hpp"
#include "multilevel/fault_injector.hpp"

#if defined(SYS_DIFF)
#include "diff/diff_io.hpp"
#endif

namespace fivp
{

MuxEvent_type CpuMultiplexerBehavior::do_warm_up_issforward(FaultInjectorBase const &fi)
{
    int timeout_ctr = 2000;
    while (true) // must be initialized from SRO/CRO
    {
        if (fi.get_injection_status() == +FaultInjection_Status::ARMED)
        {
            break;
        }
        else if (fi.get_injection_status() == +FaultInjection_Status::GENERIC_ERROR)
        {
            return MuxEvent_type::WARMUP_GENERIC_ERROR;
        }

        if (fivpcore_.done())
        {
            fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
            return MuxEvent_type::WARMUP_GENERIC_ERROR;
        }

        // wait(clk_i_.negedge_event());
        advance_simulation();
        if (--timeout_ctr <= 0)
        {
            return MuxEvent_type::WARMUP_TIMEOUT_ERROR;
        }
    }
    return MuxEvent_type::WARMUP_DONE;
}

MuxEvent_type CpuMultiplexerBehavior::do_warm_up_checkpoint(fivp::uid_entry_t switch_uid, fivp::uid_entry_t fault_uid,
                                                            FaultInjectorBase const &fi)
{
    int timeout_ctr = fault_uid.uid_ - switch_uid.uid_;
    LOG_DEBUG("[CRB] Warm-up cycles [", std::to_string(timeout_ctr), "] = Fcc[", std::to_string(fault_uid.uid_),
              "] CRB[", std::to_string(switch_uid.uid_), "] -1");
    while (timeout_ctr--) // must be initialized from SRO/CRO
    {
        if (fi.get_injection_status() == +FaultInjection_Status::ARMED)
        {
            break;
        }
        else if (fi.get_injection_status() == +FaultInjection_Status::GENERIC_ERROR)
        {
            return MuxEvent_type::WARMUP_GENERIC_ERROR;
        }
        if (fivpcore_.done())
        {
            fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
            return MuxEvent_type::WARMUP_GENERIC_ERROR;
        }

        // wait(clk_i_.negedge_event());
        advance_simulation();
    }
    return MuxEvent_type::WARMUP_DONE;
}

MuxEvent_type CpuMultiplexerBehavior::do_verify_inject_fault(FaultInjectorBase const &fi)
{
    int timeout_ctr = 10;
    MuxEvent_type ret_val = MuxEvent_type::FAULT_INJECT_ERROR;
    auto stringify_fi_config = [](FaultInjectorBase const &fi)
    { return util::concat("[", fi.get_original_target()->get_name(), "]", fi.get_fault_uid()._self()); };
    while (true)
    {
        if (fi.check_injection_status() == +FaultInjection_Status::INJECTED)
        {
            ret_val = MuxEvent_type::FAULT_INJECT_DONE;
            break;
        }
        else if (fi.get_injection_status() == +FaultInjection_Status::GENERIC_ERROR)
        {
            util::logging::LOG_ERROR("CpuMultiplexerBehavior::do_verify_inject_fault(): FI ERROR\n",
                                     stringify_fi_config(fi));
            ret_val = MuxEvent_type::FAULT_INJECT_ERROR;
            break;
        }

        // final() wakes a parked ISS coroutine when the program terminates.
        // Do not wait for another RTL clock after an armed target never fired.
        if (fivpcore_.done())
        {
            fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
            return MuxEvent_type::FAULT_INJECT_ERROR;
        }

        // wait(clk_i_.negedge_event());
        advance_simulation();
        if (--timeout_ctr <= 0)
        {
            util::logging::LOG_ERROR("CpuMultiplexerBehavior::do_verify_inject_fault(): TIMEOUT\n",
                                     stringify_fi_config(fi));
            fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION_WARMUP_TIMEOUT);
            ret_val = MuxEvent_type::FAULT_INJECT_TIMEOUT_ERROR;
            break;
        }
    }
    return ret_val;
}

MRO_Check_result CpuMultiplexerBehavior::check_mro(unsigned long long current_clock_cycle, size_t orig_faulty_target_id,
                                                   size_t orig_injection_bit, unsigned long long orig_injection_cycle)
{
    static std::vector<uint64_t> h5_inj_groups{ get_injection_cycles(
        orig_faulty_target_id, orig_injection_bit) }; // static because we will be strategically removing elements
                                                      // from it if they are out of scope

    if (current_clock_cycle != mro_.first)
    {
        util::logging::LOG_ERROR("CpuMultiplexerBehavior::check_mro(): Runtime MRO is out of date!");
        return MRO_Check_result::MRO_CHECK_ERROR;
    }

    if (mro_.second.empty())
    {
        util::logging::LOG_DEBUG("CpuMultiplexerBehavior::check_mro(): runtime diff returned equivalence.");
        return MRO_Check_result::MRO_CHECK_SELF_MASK;
    }
    else
    {
        if (__UNLIKELY(!lookup_mro_h_))
        {
            // clang-format off
                lookup_mro_h_ = std::make_unique<H5_MaskReferenceObject_Handler>(  /*h5_file_path:*/ get_mro_path()
                                                                                 , /*h5_data_set_path:*/ ""
                                                                                 , /*truncate file:*/ false
                                                                                 /*, write transposed: d.c.*/);
            // clang-format on
        }

        std::filesystem::path h5_uid_path =
            util::concat("UID_", std::to_string(orig_faulty_target_id), "_", std::to_string(orig_injection_bit));

        if (h5_inj_groups.empty())
        {
            util::logging::LOG_WARNING("CpuMultiplexerBehavior::check_mro(): Injection Cycle list in group[",
                                       h5_uid_path.string(), "] must not be empty!");
            return MRO_Check_result::MRO_CHECK_NO_LOOKUP_POSSIBLE;
        }

        // std::filesystem::path h5_ubit_injbit_path = h5_ubit_path / util::concat("G_");
        // if (lookup_mro_h_->group_exists(h5_uid_path)) // kind of pointless since we must have seen this group once if
        // h5_inj_groups is not empty
        //{
        // loop in reverse, because most likely we are matching easier then, but start from own injection
        // cycle, otherwise we would look up something that is a later injection. Which could theoretically
        // work and find a match, but we do not normally have data on later injection yet (sorted campaign).
        auto rstart_inj_cycle = std::find(h5_inj_groups.rbegin(), h5_inj_groups.rend(), orig_injection_cycle);
        // done~FIXME~: if we do it this way every time we switch dataset group we would need to reload the full
        // zero-stride -> fixed in H5_MaskReferenceObject_Handler by adding a map of read lookup cashes.
        std::vector<vrtlfi::td::UniqueElementTriplet> lookup_mro;
        std::vector<uint64_t> to_remove{};
        bool found_matching = false;

        for (auto inj_iter = rstart_inj_cycle; inj_iter != h5_inj_groups.rend(); ++inj_iter)
        {
            auto lookup_path = h5_uid_path / std::to_string(*inj_iter) / "DATA";
            util::logging::LOG_DEBUG("CpuMultiplexerBehavior::check_mro(): Opening [", lookup_path.string(), "]");
            if (lookup_mro_h_->switch_mro_context(lookup_path) == 0)
            {
                lookup_mro.clear();
                uint64_t ret_read = lookup_mro_h_->read(lookup_mro, current_clock_cycle);

                if (ret_read < current_clock_cycle)
                {
                    // we have not found this current clock cycle in the dataset. The returned value contains the
                    // largest timestamp. We can now decide to remove this dataset from the lookup, when our current
                    // simulation cycle is later than the largest timestamp -> why bother
                    util::logging::LOG_DEBUG("CpuMultiplexerBehavior::check_mro(): HDF5 I/O Error!");
                    to_remove.push_back(*inj_iter);
                }
                else
                {
                    if (ret_read == current_clock_cycle)
                    {
                        // We have actually found an MRO in this dataset at the same timestamp we are currently at. We
                        // can safely compare this MRO with our runtime's
                        if (compare_mros(mro_.second, lookup_mro) == 1)
                        {

                            util::logging::LOG_INFO(
                                "CpuMultiplexerBehavior::check_mro(): Sim_cycle[", std::to_string(current_clock_cycle),
                                "] lookup diff returned equivalence. Lookup at [", lookup_path.string(), "]");

                            lookup_mro_id_.target_id_ = orig_faulty_target_id; // orig_faulty_target;
                            lookup_mro_id_.inj_bit_ = orig_injection_bit;
                            lookup_mro_id_.inj_cycle_ =
                                static_cast<size_t>(*inj_iter); // here we want the lookup's injection cycle to
                            // stand so we can locate its experiment's data
                            lookup_mro_id_.sim_clock_cycle_ = current_clock_cycle;

                            // return MRO_Check_result::MRO_CHECK_LOOKUP_MASK;
                            found_matching = true;
                            break; // found match break loop
                        }
                    }
                    else
                    {
                        // keep this dataset in the lookup, there might be cycles to consider
                        // FIXME: Is this a good idea? We do not even know if there might be a future MRO to use.
                    }
                }
            }
            else
            {
                // util::logging::LOG_ERROR("CpuMultiplexerBehavior::check_mro(): HDF5 I/O Error!");
                // return MRO_Check_result::MRO_CHECK_ERROR;
                to_remove.push_back(*inj_iter);
                util::logging::LOG_DEBUG("CpuMultiplexerBehavior::check_mro(): No DATA in [", lookup_path.string(),
                                         "]");
            }
        }

        // cleanup also FIXME, it's getting late...
        h5_inj_groups.erase(
            std::remove_if(h5_inj_groups.begin(), h5_inj_groups.end(), [&to_remove](uint64_t x)
                           { return std::find(to_remove.begin(), to_remove.end(), x) != to_remove.end(); }),
            h5_inj_groups.end());

        return found_matching ? MRO_Check_result::MRO_CHECK_LOOKUP_MASK : MRO_Check_result::MRO_CHECK_MISMATCH;
    }

    return MRO_Check_result::UNDEF;
}

int CpuMultiplexerBehavior::write_mro(uint64_t current_clock_cycle, size_t orig_faulty_target_id,
                                      size_t orig_injection_bit, size_t orig_injection_cycle)
{
#if defined(FIVP_NO_MRO_STORAGE)
    // Do not copy the current difference into a retained history or open a
    // payload writer. Existing read-only MRO lookups remain independent.
    return 0;
#else
    static std::filesystem::path h5_uid_path =
        util::concat("UID_", std::to_string(orig_faulty_target_id), "_", std::to_string(orig_injection_bit));
    // write own MRO entry here!
    util::logging::LOG_DEBUG("CpuMultiplexerBehavior::write_mro(): Writing new MRO at sim_cycle[",
                             std::to_string(current_clock_cycle), "]");
    if (__UNLIKELY(!context_mro_h_))
    {
        // clang-format off
        context_mro_h_ = std::make_unique<H5_MaskReferenceObject_Handler>(  /*h5_file_path:*/ get_mro_path()
                                                                          , /*h5_data_set_path:*/
                                                                          h5_uid_path /
                                                                          std::to_string(orig_injection_cycle) / "DATA"
                                                                          , /*truncate file:*/ false
                                                                          , /*write transposed:*/ true);
        // clang-format on
    }
    // NOTE: H5_MaskReferenceObject_Handler::write() does not flush to file. Only if rotation size
    // exceeds or object is deleted
    return context_mro_h_->write(mro_.second, current_clock_cycle);
#endif // FIVP_NO_MRO_STORAGE
}
#if defined(SYS_DIFF)
int CpuMultiplexerBehavior::write_diff(uint64_t current_clock_cycle, size_t orig_faulty_target_id,
                                       size_t orig_injection_bit, size_t orig_injection_cycle, std::size_t rtl_dhash,
                                       std::size_t sys_dhash,
                                       std::vector<vrtlfi::td::UniqueElementTriplet> const &rtl_diff,
                                       std::vector<vrtlfi::td::UniqueElementTriplet> const &sys_diff)
{
#if defined(FIVP_NO_MRO_STORAGE)
    // Only checkpoint-diff persistence is disabled. The caller has already
    // computed and submitted the RTL/system hashes to Dhash. CRO/reference
    // creation and terminal captures use separate paths.
    return 0;
#else
    int ret = 0;
    static std::filesystem::path h5_uid_path =
        util::concat("UID_", std::to_string(orig_faulty_target_id), "_", std::to_string(orig_injection_bit));
    // write own MRO entry here!
    util::logging::LOG_DEBUG("CpuMultiplexerBehavior::write_diff(): Writing new DIFF entry at sim_cycle[",
                             std::to_string(current_clock_cycle), "]");
    if (!rtl_diff.empty())
    {
        if (__UNLIKELY(!context_rtl_diff_h_))
        {
            // clang-format off                                                                          , /*write transposed:*/ true);
            context_rtl_diff_h_ = std::make_unique<Diff_IO_Handler>(
                /*h5_file_path:*/ get_mro_path(),
                /*h5_data_set_path:*/ h5_uid_path / std::to_string(orig_injection_cycle), "rtl");
            // clang-format on
        }
        ret |= context_rtl_diff_h_->write(rtl_dhash, std::vector<vrtlfi::td::UniqueElementTriplet>{ rtl_diff },
                                          current_clock_cycle);
    }

    if (!sys_diff.empty())
    {
        if (__UNLIKELY(!context_sys_diff_h_))
        {
            // clang-format off
            context_sys_diff_h_ = std::make_unique<Diff_IO_Handler>( /*h5_file_path:*/ get_mro_path()
                                                                   , /*h5_data_set_path:*/ h5_uid_path / std::to_string(orig_injection_cycle), "sys");
            // clang-format on
        }
        ret |= context_sys_diff_h_->write(sys_dhash, std::vector<vrtlfi::td::UniqueElementTriplet>{ sys_diff },
                                          current_clock_cycle);
    }
    return ret;
#endif // FIVP_NO_MRO_STORAGE
}
#endif
std::vector<uint64_t> const &CpuMultiplexerBehavior::get_injection_cycles(size_t target_id, size_t inj_bit)
{
    std::filesystem::path h5_uid_path = util::concat("UID_", std::to_string(target_id), "_", std::to_string(inj_bit));

    // there exists a group for the current faulty uid aka. (file/UID_<target_id>_<inj_bit>)
    // now let's get all injection cycle groups.
    // done~FIXME~: find a way to cache this variable instead of fetching it fresh all the time. This
    // variable won't change and its lookup itself is also FILE I/O (H5 metadata)

    if (available_injcycles_cash_.find(h5_uid_path) == available_injcycles_cash_.end())
    {
        if (__UNLIKELY(!lookup_mro_h_))
        {
            // clang-format off
                lookup_mro_h_ = std::make_unique<H5_MaskReferenceObject_Handler>(  /*h5_file_path:*/ get_mro_path()
                                                                                 , /*h5_data_set_path:*/ ""
                                                                                 , /*truncate file:*/ false
                                                                                 /*, write transposed: d.c.*/);
            // clang-format on
        }
        if (lookup_mro_h_->group_exists(h5_uid_path))
        {
            // available_injcycles_cash_[h5_uid_path] = {};
            for (auto const &inj_cycle_path_str : lookup_mro_h_->list_groups(h5_uid_path))
            {
                unsigned long long inj_cycle;
                try
                {
                    inj_cycle = boost::lexical_cast<uint64_t>(inj_cycle_path_str.string());
                }
                catch (boost::bad_lexical_cast &e)
                {
                    util::logging::LOG_ERROR("CpuMultiplexerBehavior::get_injection_cycles(): failed to lexical cast "
                                             "to injection cycle of lookup. Lookup at [",
                                             inj_cycle_path_str.string(), "]");
                }
                available_injcycles_cash_[h5_uid_path].push_back(inj_cycle);
            }
        }
        else
        {
            available_injcycles_cash_[h5_uid_path] = {};
        }
    }
    return available_injcycles_cash_.at(h5_uid_path);
}

std::filesystem::path const &CpuMultiplexerBehavior::get_mro_path(void) const
{
    return fivpcore_.frontend().get_mro_path();
}

void CpuMultiplexerBehavior::console_log(tlm::tlm_generic_payload &gp, const char *name) const
{
    static const long DEBUG_START{ 0 };
    static const long DEBUG_END{ 0xFFFFFFFF };

    auto cc = fivpcore_.get_time<fivp::cc_t>();

    if (cc >= DEBUG_START && cc <= DEBUG_END)
    {
        std::stringstream ss;
        ss << std::setw(4) << std::dec << cc << " " << std::setw(5) << std::hex << gp.get_address()
           << ": ------------------- " << name << " "
            //<< std::setw(4) << std::dec << etiss_clock << " (etiss clock)"
            ;
        util::logging::LOG_OBLIGAT(ss.str());
    }
}

void CpuMultiplexerBehavior::log_gp(tlm::tlm_generic_payload &gp) const
{
    static const long DEBUG_START{ 0 };
    static const long DEBUG_END{ 0xFFFFFFFF };

    auto cc = fivpcore_.get_time<fivp::cc_t>();

    if (cc >= DEBUG_START && cc <= DEBUG_END)
    {
        std::stringstream ss;
        std::ios oldState(nullptr);
        oldState.copyfmt(std::cout);

        ss << "            "
           << (gp.is_read() ? "TLM_READ_COMMAND" : (gp.is_write() ? "TLM_WRITE_COMMAND" : "TLM_IGNORE_COMMAND"))
           << ", addr: 0x" << std::hex << gp.get_address() << ", data len: " << gp.get_data_length() << ", data: 0x";
        for (int i = gp.get_data_length(); i > 0; i--)
            ss << std::setfill('0') << std::setw(2) << std::right << std::hex << (int)gp.get_data_ptr()[i - 1];
        ss << ", streaming width: "
           << gp.get_streaming_width()
           /* << ", byte enable ptr: " << gp.get_byte_enable_ptr() */
           << ", dmi: " << (gp.is_dmi_allowed() ? "true" : "false")
           << ", response status: " << gp.get_response_status();
        util::logging::LOG_DEBUG(ss.str());
        std::cout.copyfmt(oldState);
    }
}

void CpuMultiplexerBehavior::prepare_finish_mask_ref(void)
{
    fivpcore_.write_diff_mask_reference(lookup_mro_id_);
}

#if defined(DHASH_ENABLED)
void CpuMultiplexerBehavior::prepare_finish_dhash_hit(void)
{
    fivpcore_.write_dhash_reference(dhash_hit_request_, dhash_hit_response_);
}
#endif

std::vector<vrtlfi::td::UniqueElementTriplet> CpuMultiplexerBehavior::generate_system_hash_diff_mro(
    std::filesystem::path const &cro_dir, uint64_t current_clock_cycle) const
{
    static std::vector<vrtlfi::td::UniqueElementTriplet> s_syshash_diff{};
    static uint64_t last_cycle = 0;

    if (current_clock_cycle != last_cycle)
    {
        last_cycle = current_clock_cycle;
        // generate the current system hashes
        s_syshash_diff = generate_system_hashes();

        // load the reference simulation system hash
        std::vector<vrtlfi::td::UniqueElementTriplet> uets_from_file;
        std::ifstream in_syshash_file;
        in_syshash_file.open((cro_dir / "syshashes.bin").string().c_str(), std::ifstream::binary | std::ifstream::in);
        if (__UNLIKELY(in_syshash_file.is_open()))
        {
            vrtlfi::td::UniqueElementTriplet e;
            while (in_syshash_file.read((char *)&e, sizeof(vrtlfi::td::UniqueElementTriplet)))
            {
                uets_from_file.push_back(e);
            }
            in_syshash_file.close();
        }

        // now diff the current system hash with the file hashes
        for (auto &uet : s_syshash_diff)
        {
            auto file_uet = std::find_if(
                uets_from_file.begin(), uets_from_file.end(), [&uet](auto const &file_uet)
                { return (file_uet.target_id_ == uet.target_id_) && (file_uet.element_id_ == uet.element_id_); });
            if (file_uet != uets_from_file.end())
            {
                uet.val_ ^= file_uet->val_;
            }
            else
            {
                uet.val_ = -1;
            }
        }

        // remove the UET iff the diff indicates 0
        s_syshash_diff.erase(
            std::remove_if(s_syshash_diff.begin(), s_syshash_diff.end(), [](auto const &it) { return it.val_ == 0; }),
            s_syshash_diff.end());
    }

    return s_syshash_diff;
}

#if defined(DHASH_ENABLED) && defined(DYNAMIC_SYSHASH_ENABLED)
#include <boost/container_hash/hash.hpp>

/*
std::size_t hash_tlm_transaction(tlm::tlm_generic_payload const &gp, std::size_t issue_address)
{

    std::size_t seed = issue_address; // just use the input address as the hash seed.
    boost::hash_range(seed, gp.get_data_ptr(), gp.get_data_ptr() + (gp.get_data_length() - 1) );
    boost::hash_range(seed, gp.get_byte_enable_ptr(), gp.get_byte_enable_ptr() + (gp.get_byte_enable_length() - 1) );
    return seed;
}
*/

std::size_t hash_value(tlm::tlm_generic_payload const &gp)
{
    // TODO: not sure here... whether to loop over the data elements+byte enable or just raw-hash the full transaction
    // data. latter would be nice if tlm transactions can be serialized. Former is should always work fine, but needs
    // attention on what "makes a transaction" in our use case: address, data (+len), byte_enable, timing (???), whether
    // the data modfied the target (SYS)? data, byte enable
    std::size_t seed = static_cast<std::size_t>(gp.get_address());
#if defined(OLD_TLM_HASH) // there is most likely a bug. `hash_range` on continous raw data (e.g., byte array) works
                          // similarly to how a std::vector is initialized from raw array, i.e. the end iterator should
                          // be first_element+size_of_array
    if (__LIKELY(gp.get_data_length()))
        boost::hash_range(seed, gp.get_data_ptr(), gp.get_data_ptr() + (gp.get_data_length() - 1));
    if (__UNLIKELY(gp.get_byte_enable_length()))
        boost::hash_range(seed, gp.get_byte_enable_ptr(), gp.get_byte_enable_ptr() + (gp.get_byte_enable_length() - 1));
#else
    if (__LIKELY(gp.get_data_ptr()))
    {
        boost::hash_range(seed, gp.get_data_ptr(), gp.get_data_ptr() + gp.get_data_length());
    }
    if (__UNLIKELY(gp.get_byte_enable_ptr()))
    {
        boost::hash_range(seed, gp.get_byte_enable_ptr(), gp.get_byte_enable_ptr() + gp.get_byte_enable_length());
    }
#endif
    // TODO: Do we also want to combine the TLM_RESPONSE into the hash?
    return seed;
}

void CpuMultiplexerBehavior::syshash_combine_transaction(tlm::tlm_generic_payload const &gp)
{
    if (gp.get_command() == tlm::TLM_READ_COMMAND)
    {
        // TODO: Right now we ingnore SYS state altering READs. E.g., if peripherals are used, we should check, whether
        // the read transaction modified SYS and include this transaction in the
    }
    else
    {
        boost::hash_combine(dyn_syshash_, hash_value(gp));
    }
}
#endif // defined(DHASH_ENABLED) && defined(DYNAMIC_SYSHASH_ENABLED)

#if defined(SYS_DIFF)
void CpuMultiplexerBehavior::trace_def_address(tlm::tlm_generic_payload const &gp)
{
    if (gp.get_command() == tlm::TLM_READ_COMMAND)
    {
        // TODO: Right now we ingnore SYS state altering READs. E.g., if peripherals are used, we should check, whether
        // the read transaction modified SYS and include this transaction in the
    }
    else
    {
        auto addr = gp.get_address() & (~0x3); // get address and normalize address to 32-bit wide elements. Does not
                                               // matter which byte of 4 are acessed
        def_addrs_.insert(addr);

        // if (addr < def_addr_lo_) def_addr_lo_ = addr;
        // if (addr > def_addr_hi_) def_addr_hi_ = addr;

        // auto find = std::find_if(def_ranges_.begin(), def_ranges_.end(), [addr](auto x) { return (addr>= x.lo_) &&
        // (addr <= hi_); }); if (find != def_ranges_.end()) // not within known def ranges, expand

        // auto find = std::find_if(def_addrs_.begin(), def_addrs_.end(), [addr](auto x) { return x >= addr; });
        // if (find != def_addrs_.end() && *find == addr)
        //{
        //     // is not end of list, but is already in list. So leave
        //     return;
        // }
        // def_addrs_.emplace(find, addr);
    }
}
#endif

} // namespace fivp
