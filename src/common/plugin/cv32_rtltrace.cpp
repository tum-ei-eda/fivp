// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

#include "plugin/cv32_rtltrace.hpp"
#include "proxyfabric.hpp"
#include "util/utility.hpp"

namespace pf::plugin
{

CV32RTLTrace::CV32RTLTraceConfig::CV32RTLTraceConfig()
{
    set("trace_ranges", ""); // Inclusive cycle pairs: cc0:cc1;cc2:cc3.
}

uint32_t CV32RTLTrace::sample_event_flags()
{
    uint32_t event_flags = 0;
    event_flags |= (static_cast<uint32_t>(instr_req_o.sample() & 0x1) << 1);
    event_flags |= (static_cast<uint32_t>(instr_rvalid_i.sample() & 0x1) << 2);
    event_flags |= (static_cast<uint32_t>(fetch_valid.sample() & 0x1) << 3);
    event_flags |= (static_cast<uint32_t>(decode_ready.sample() & 0x1) << 4);
    event_flags |= (static_cast<uint32_t>(fence.sample() & 0x1) << 5);
    event_flags |= (static_cast<uint32_t>(exc_irq.sample() & 0x1) << 16);
    event_flags |= (static_cast<uint32_t>(exc_pmp.sample() & 0x1) << 17);
    event_flags |= (static_cast<uint32_t>(exc_fetch.sample() & 0x1) << 18);
    event_flags |= (static_cast<uint32_t>(exc_ill_instr.sample() & 0x1) << 19);
    event_flags |= (static_cast<uint32_t>(exc_ebreak.sample() & 0x1) << 20);
    event_flags |= (static_cast<uint32_t>(exc_ecall.sample() & 0x1) << 21);
    return event_flags;
}

void CV32RTLTrace::sample()
{
    if (!Plugin::logger_)
        return;
    const auto time_stamp = pf_->get_time();
    if (std::find_if(tracesegs_.begin(), tracesegs_.end(), find_fitting_ccseg(time_stamp)) == tracesegs_.end())
        return;
    if (__UNLIKELY(reset.sample() != 0))
    {
        // Preserve the legacy reset-row bytes, including the missing comma.
        log(pf::util::concatenate(BOOST_TO_STRING(time_stamp), "0,0,0,0,0,0,0,0,1\n"));
        return;
    }
    const auto event_flags = sample_event_flags();
    log(pf::util::concatenate(
        BOOST_TO_STRING(time_stamp), ",", TO_HEXSTR(instr_addr_o.sample()), ",", TO_HEXSTR(instr_rdata_i.sample()), ",",
        TO_HEXSTR(fetch_pc.sample()), ",", TO_HEXSTR(fetch_idata.sample()), ",", TO_HEXSTR(decode_pc.sample()), ",",
        TO_HEXSTR(decode_idata.sample()), ",", TO_HEXSTR(exc_cause.sample()), ",", TO_HEXSTR(event_flags)));
}

CV32RTLTrace::CV32RTLTrace(const sc_core::sc_module_name name, pf::ProxyFabric const *pf,
                           const std::string &vrtl_core_name, const pf::util::Config &loadcfg,
                           std::filesystem::path output_path)
    : Plugin(static_cast<const char *>(name), pf, loadcfg.getSubConfig(static_cast<const char *>(name)), output_path)
    , sc_module(name)

    , reset(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".reset"), 0x1UL)
    , fence(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".fence"), 0xFF)

    , instr_req_o(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".instr_req_o"), 0x1UL)
    , instr_addr_o(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".instr_addr_o"), 0xffffffffUL)
    , instr_rvalid_i(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".instr_rvalid_i"), 0x1UL)
    , instr_rdata_i(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".instr_rdata_i"), 0xffffffffUL)

    , exc_irq(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".exc_irq"), 0x1UL)
    , exc_pmp(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".exc_pmp"), 0x1UL)
    , exc_fetch(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".exc_fetch"), 0x1UL)
    , exc_ill_instr(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".exc_ill_instr"), 0x1UL)
    , exc_ebreak(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".exc_ebreak"), 0x1UL)
    , exc_ecall(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".exc_ecall"), 0x1UL)
    , exc_cause(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".exc_cause"), 0x1fUL)

    , fetch_pc(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".if.pc"), 0xffffffffUL)
    , fetch_idata(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".if.idata"), 0xffffffffUL)
    , fetch_valid(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".if.valid"), 0x1UL)

    , decode_pc(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".id.pc"), 0xffffffffUL)
    , decode_idata(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".id.idata"), 0xffffffffUL)
    , decode_ready(vrtlfi::pi::SignalCapture::retrieve(vrtl_core_name + ".id.ready"), 0x1UL)

{
    CV32RTLTraceConfig config;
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
        Plugin::logger_->set_header("cycle,pre[addr],pre[data],if[pc],if[idata],de[pc],de[idata],ecause,event_flags\n");

    if (has_segments())
    {
        // Keep the handle for later sensitivity registration and the initial invocation.
        f_sample_handle_ = sc_core::sc_get_curr_simcontext()->create_method_process(
            "sample", false, SC_MAKE_FUNC_PTR(SC_CURRENT_USER_MODULE, sample), this, 0);
        this->sensitive << f_sample_handle_;
        this->sensitive_pos << f_sample_handle_;
        this->sensitive_neg << f_sample_handle_;
    }
}

void CV32RTLTrace::sample_h5(CV32TraceWriter &writer)
{
    auto time_stamp = pf_->get_time();

    auto ccseg_it = std::find_if(tracesegs_.begin(), tracesegs_.end(), find_fitting_ccseg(time_stamp));
    if (ccseg_it != tracesegs_.end())
    {
        const auto event_flags = sample_event_flags();

        CV32TraceWriter::Record d{
            .cc_{ time_stamp },
            .prefetch_addr_{ instr_addr_o.sample() },
            .prefetch_data_{ instr_rdata_i.sample() },
            .fetch_pc_{ fetch_pc.sample() },
            .fetch_data_{ fetch_idata.sample() },
            .decode_pc_{ decode_pc.sample() },
            .decode_data_{ decode_idata.sample() },
            .ecause_{ exc_cause.sample() },
            .eventflags_{ event_flags },
        };

        writer.write(d);
    }
}

CV32TraceWriter::CV32TraceWriter(std::filesystem::path h5_out_file_path, std::filesystem::path h5_group_path)
    : h5_handler_(h5_out_file_path, h5_group_path, "rtl", /*trunc_file=*/false, /*auto_flush=*/false)
{
    h5_handler_.init_base_element_type(
        [&](H5::CompType &h5_element_t) -> int
        {
            h5_element_t.insertMember("clock_cycle", HOFFSET(Record, cc_), H5::PredType::NATIVE_UINT64);
            h5_element_t.insertMember("fe_addr", HOFFSET(Record, prefetch_addr_), H5::PredType::NATIVE_UINT32);
            h5_element_t.insertMember("fe_dat", HOFFSET(Record, prefetch_data_), H5::PredType::NATIVE_UINT32);
            h5_element_t.insertMember("if_pc", HOFFSET(Record, fetch_pc_), H5::PredType::NATIVE_UINT32);
            h5_element_t.insertMember("if_dat", HOFFSET(Record, fetch_data_), H5::PredType::NATIVE_UINT32);
            h5_element_t.insertMember("de_pc", HOFFSET(Record, decode_pc_), H5::PredType::NATIVE_UINT32);
            h5_element_t.insertMember("de_dat", HOFFSET(Record, decode_data_), H5::PredType::NATIVE_UINT32);
            h5_element_t.insertMember("ecause", HOFFSET(Record, ecause_), H5::PredType::NATIVE_UINT32);
            h5_element_t.insertMember("eflags", HOFFSET(Record, eventflags_), H5::PredType::NATIVE_UINT32);
            return 0;
        });
}

} // namespace pf::plugin
