// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////
/// @file cva6_rtltrace.cpp
/// @date 2021-05-27
////////////////////////////////////////////////////////////////////////////////

#include "pf/plugin/rtltrace.hpp"

#include <boost/lexical_cast.hpp>
#include <boost/format.hpp>

#include "util/utility.hpp"
#include "proxyfabric.hpp"

pf::plugin::Plugin::ret_t RTLTrace::init(void)
{
    return Plugin::RET::OK;
}

pf::plugin::Plugin::ret_t RTLTrace::eval(uint64_t, bool)
{
    return Plugin::RET::OK;
}

void RTLTrace::sample(void)
{
    const auto cycle = pf_->get_time();
    if (Plugin::logger_)
    {
        auto ccseg_it = std::find_if(tracesegs_.begin(), tracesegs_.end(), find_fitting_ccseg(cycle));
        if (ccseg_it != tracesegs_.end())
        {
            std::string msg;
            if (__UNLIKELY(reset.sample() != 0))
            {
                msg = pf::util::concatenate(BOOST_TO_STRING(cycle), ",,,,,,,,,,,,,,R,\n");
            }
            else
            {
                msg = pf::util::concatenate(
                    // CYCLE
                    BOOST_TO_STRING(cycle), ",",
                    // PCGEN
                    TO_HEXSTR_64(frontend_PCGEN_npc.sample()), ",",
                    // FETCH
                    CHOOSE_EX(frontend_IF_instr_valid.sample() && !frontend_IF_flush.sample(),
                              CSV_CONCAT(TO_HEXSTR_64(frontend_IF_icache_vaddr.sample()),
                                         TO_HEXSTR_64(frontend_IF_icache_data.sample())),
                              ","),
                    ",",

                    // DECODE
                    CHOOSE_EX(decode_fetch_entry_rdy.sample() && !decode_flush.sample() && decode_ack.sample(),
                              CSV_CONCAT(TO_HEXSTR_64(decode_instr_pc.sample()),
                                         TO_HEXSTR_64(decode_instr_ex_tval.sample() &
                                                      (decode_instr_iscompr.sample() ? 0xffffUL : 0xffffffffUL))),
                              ","),
                    ",",

                    // DECODE
                    CHOOSE_EX(issue_scb_ack.sample() && !issue_flush.sample(),
                              CSV_CONCAT(TO_HEXSTR_64(issue_scb_instr_pc.sample()),
                                         TO_HEXSTR_64(issue_scb_instr_data.sample() &
                                                      (issue_scb_instr_iscompr.sample() ? 0xffffUL : 0xffffffffUL))),
                              ","),
                    ",",

                    // COMMIT 0
                    CHOOSE_EX(commit_port0_ack.sample() && !commit_port0_except.sample(),
                              CSV_CONCAT(TO_HEXSTR_64(commit_port0_pc.sample()),
                                         TO_HEXSTR_64(commit_port0_ex_tval.sample() &
                                                      (commit_port0_iscompr.sample() ? 0xffffUL : 0xffffffffUL))),
                              ","),
                    ",", CHOOSE_EX(commit_port0_except.sample(), TO_HEXSTR_64(commit_port0_ex_cause.sample()), ""), ",",

                    // COMMIT 1
                    CHOOSE_EX(commit_port1_ack.sample() && !commit_port1_except.sample(),
                              CSV_CONCAT(TO_HEXSTR_64(commit_port1_pc.sample()),
                                         TO_HEXSTR_64(commit_port1_ex_tval.sample() &
                                                      (commit_port1_iscompr.sample() ? 0xffffUL : 0xffffffffUL))),
                              ","),
                    ",", CHOOSE_EX(commit_port1_except.sample(), TO_HEXSTR_64(commit_port1_ex_cause.sample()), ""), ",",

                    CHOOSE_EX(commit_port0_except.sample() || commit_port1_except.sample(), "E", ""), ",",
                    TO_HEXSTR_64(priv_lvl.sample()));
            }
            log(msg);
        }
    }
}

pf::plugin::Plugin::ret_t RTLTrace::final(uint64_t cycle)
{
    return Plugin::RET::OK;
}

RTLTrace::RTLTraceConfig::RTLTraceConfig(void)
{
    set("trace_ranges", ""); // {cc0:cc1;cc2;cc3;...ccN-1:ccN}
}

RTLTrace::RTLTrace(const sc_core::sc_module_name name, pf::ProxyFabric const *pf, const std::string &vrtl_core_name,
                   const pf::util::Config &loadcfg, std::filesystem::path output_path)
    : Plugin(static_cast<const char *>(name), pf, loadcfg.getSubConfig(static_cast<const char *>(name)), output_path)
    , sc_core::sc_module(name)
    , priv_lvl(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".priv_lvl"), 0x3UL)
    , reset(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".reset"), 0x1UL)
    , frontend_PCGEN_npc(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".fe.pcgen.npc"), 0xffffffffffffffffUL)
    , frontend_IF_instr_valid(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".fe.if.instr.valid"), 0x3UL)
    , frontend_IF_flush(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".fe.flush"), 0x1UL)
    , frontend_IF_icache_vaddr(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".fe.if.icache_vaddr"),
                               0xffffffffffffffffUL)
    , frontend_IF_icache_data(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".fe.if.icache_data"), 0xffffffffUL)
    , decode_ack(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".de.ack"), 0x1UL)
    , decode_flush(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".de.flush"), 0x1UL)
    , decode_fetch_entry_rdy(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".de.fetch_entry_rdy"), 0x1UL)
    , decode_instr_pc(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".de.instr.pc"), 0xffffffffffffffffUL)
    , decode_instr_ex_tval(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".de.instr.ex.tval"), 0xffffffffUL)
    , decode_instr_iscompr(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".de.instr.iscompr"), 0x1UL)
    , issue_scb_ack(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".is.scb.ack"), 0x1UL)
    , issue_flush(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".is.flush"), 0x1UL)
    , issue_scb_instr_pc(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".is.scb.instr.pc"), 0xffffffffffffffffUL)
    , issue_scb_instr_data(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".is.scb.instr.ex.tval"), 0xffffffffUL)
    , issue_scb_instr_iscompr(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".is.scb.instr.iscompr"), 0x1UL)
    , commit_port0_ack(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[0].ack"), 0x1UL)
    , commit_port0_except(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[0].except"), 0x1UL)
    , commit_port0_pc(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[0].pc"), 0xffffffffffffffffUL)
    , commit_port0_ex_tval(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[0].ex.tval"), 0xffffffffffffffffUL)
    , commit_port0_ex_cause(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[0].ex.cause"),
                            0xffffffffffffffffUL)
    , commit_port0_iscompr(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[0].iscompr"), 0x1UL)
    , commit_port1_ack(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[1].ack"), 0x1UL)
    , commit_port1_except(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[1].except"), 0x1UL)
    , commit_port1_pc(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[1].pc"), 0xffffffffffffffffUL)
    , commit_port1_ex_tval(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[1].ex.tval"), 0xffffffffffffffffUL)
    , commit_port1_ex_cause(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[1].ex.cause"),
                            0xffffffffffffffffUL)
    , commit_port1_iscompr(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".co[1].iscompr"), 0x1UL)
{
    RTLTraceConfig config;
    config.update_existing(loadcfg.getSubConfig(name_));

    std::string ranges_str = config.get(std::string("trace_ranges"));
    if (ranges_str != "")
    {
        auto ranges = vrtlfi::util::split_inistring(ranges_str, ";");

        for (const auto &range : ranges)
        {
            auto interval = vrtlfi::util::split_inistring(range, ":");
            auto end = pf::util::lexical_cast<uint64_t>(interval[0]);
            auto start = pf::util::lexical_cast<uint64_t>(interval[1]);

            auto ccseg = std::make_unique<CcSegment>(start, end);
            tracesegs_.push_back(std::move(ccseg));
        }
    }

    if (Plugin::logger_)
        Plugin::logger_->set_header(
            "cycle,pcgen[addr],fe[pc],fe[idata],de[pc],de[idata],is[pc],is[idata],co[0][pc],co[0]["
            "idata],co[0][ecause],co[1][pc],co[1][idata],co[1][ecause],event,priv_level\n");
    if (has_segments())
    {
        sample_handle_ = sc_core::sc_get_curr_simcontext()->create_method_process(
            "sample", false, SC_MAKE_FUNC_PTR(SC_CURRENT_USER_MODULE, sample), this, nullptr);
        sensitive << sample_handle_;
        dont_initialize();
    }
}

void H5_RTLTrace::sample(void)
{
    const auto cycle = pf_->get_time();
    if (std::find_if(tracesegs_.begin(), tracesegs_.end(), find_fitting_ccseg(cycle)) == tracesegs_.end())
        return;
    const uint32_t flags = (reset.sample() != 0) |
                           ((frontend_IF_instr_valid.sample() && !frontend_IF_flush.sample()) << 1) |
                           ((decode_fetch_entry_rdy.sample() && !decode_flush.sample() && decode_ack.sample()) << 2) |
                           ((issue_scb_ack.sample() && !issue_flush.sample()) << 3) |
                           ((commit_port0_ack.sample() && !commit_port0_except.sample()) << 4) |
                           ((commit_port1_ack.sample() && !commit_port1_except.sample()) << 5) |
                           ((commit_port0_except.sample() != 0) << 6) | ((commit_port1_except.sample() != 0) << 7);
    raw_payload_data_t row{};
    row.clock_cycle = cycle;
    row.pcgen = frontend_PCGEN_npc.sample();
    row.fetch_pc = frontend_IF_icache_vaddr.sample();
    row.decode_pc = decode_instr_pc.sample();
    row.issue_pc = issue_scb_instr_pc.sample();
    row.commit0_pc = commit_port0_pc.sample();
    row.commit1_pc = commit_port1_pc.sample();
    row.commit0_cause = commit_port0_ex_cause.sample();
    row.commit1_cause = commit_port1_ex_cause.sample();
    row.fetch_data = frontend_IF_icache_data.sample();
    row.decode_data = decode_instr_ex_tval.sample() & (decode_instr_iscompr.sample() ? 0xffffU : 0xffffffffU);
    row.issue_data = issue_scb_instr_data.sample() & (issue_scb_instr_iscompr.sample() ? 0xffffU : 0xffffffffU);
    row.commit0_data = commit_port0_ex_tval.sample() & (commit_port0_iscompr.sample() ? 0xffffU : 0xffffffffU);
    row.commit1_data = commit_port1_ex_tval.sample() & (commit_port1_iscompr.sample() ? 0xffffU : 0xffffffffU);
    row.event_flags = flags;
    row.privilege = priv_lvl.sample();
    h5_handler_.write(row);
}

int H5_RTLTrace::flush(void)
{
    return h5_handler_.flush();
}

H5_RTLTrace::H5_RTLTrace(const sc_core::sc_module_name name, pf::ProxyFabric const *pf,
                         const std::string &vrtl_core_name, const pf::util::Config &loadcfg,
                         std::filesystem::path output_path, std::filesystem::path h5_out_file_path,
                         std::filesystem::path h5_group_path)
    : RTLTrace(name, pf, vrtl_core_name, loadcfg, output_path)
    , h5_handler_(h5_out_file_path, h5_group_path, "rtl", false, false)
{
    h5_handler_.init_base_element_type(
        [](H5::CompType &type) -> int
        {
            type.insertMember("clock_cycle", HOFFSET(raw_payload_data_t, clock_cycle), H5::PredType::NATIVE_UINT64);
            type.insertMember("pcgen", HOFFSET(raw_payload_data_t, pcgen), H5::PredType::NATIVE_UINT64);
            type.insertMember("fetch_pc", HOFFSET(raw_payload_data_t, fetch_pc), H5::PredType::NATIVE_UINT64);
            type.insertMember("decode_pc", HOFFSET(raw_payload_data_t, decode_pc), H5::PredType::NATIVE_UINT64);
            type.insertMember("issue_pc", HOFFSET(raw_payload_data_t, issue_pc), H5::PredType::NATIVE_UINT64);
            type.insertMember("commit0_pc", HOFFSET(raw_payload_data_t, commit0_pc), H5::PredType::NATIVE_UINT64);
            type.insertMember("commit1_pc", HOFFSET(raw_payload_data_t, commit1_pc), H5::PredType::NATIVE_UINT64);
            type.insertMember("commit0_cause", HOFFSET(raw_payload_data_t, commit0_cause), H5::PredType::NATIVE_UINT64);
            type.insertMember("commit1_cause", HOFFSET(raw_payload_data_t, commit1_cause), H5::PredType::NATIVE_UINT64);
            type.insertMember("fetch_data", HOFFSET(raw_payload_data_t, fetch_data), H5::PredType::NATIVE_UINT32);
            type.insertMember("decode_data", HOFFSET(raw_payload_data_t, decode_data), H5::PredType::NATIVE_UINT32);
            type.insertMember("issue_data", HOFFSET(raw_payload_data_t, issue_data), H5::PredType::NATIVE_UINT32);
            type.insertMember("commit0_data", HOFFSET(raw_payload_data_t, commit0_data), H5::PredType::NATIVE_UINT32);
            type.insertMember("commit1_data", HOFFSET(raw_payload_data_t, commit1_data), H5::PredType::NATIVE_UINT32);
            type.insertMember("event_flags", HOFFSET(raw_payload_data_t, event_flags), H5::PredType::NATIVE_UINT32);
            type.insertMember("privilege", HOFFSET(raw_payload_data_t, privilege), H5::PredType::NATIVE_UINT8);
            return 0;
        });
}
