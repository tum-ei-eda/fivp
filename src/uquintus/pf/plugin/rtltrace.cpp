// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "pf/plugin/rtltrace.hpp"
#include "proxyfabric.hpp"
#include "util/utility.hpp"
#include <algorithm>
#include <charconv>
#include <sstream>
#include <stdexcept>

RTLTrace::RTLTrace(sc_core::sc_module_name name, pf::ProxyFabric const *pf, const std::string &module,
                   const pf::util::Config &config, std::filesystem::path output_path)
    : Plugin(static_cast<const char *>(name), pf, config.getSubConfig(static_cast<const char *>(name)), output_path)
    , sc_module(name)
    , stages_{ Stage(module + ".if"), Stage(module + ".id"), Stage(module + ".ex"), Stage(module + ".mem"),
               Stage(module + ".wb") }
    , reset_(vrtlfi::pi::SignalCapture::retrieve(module + ".reset"), 1)
    , privilege_(vrtlfi::pi::SignalCapture::retrieve(module + ".priv_lvl"), 3)
    , retire_(vrtlfi::pi::SignalCapture::retrieve(module + ".wb.retire"), 1)
    , exception_(vrtlfi::pi::SignalCapture::retrieve(module + ".wb.exception"), 1)
    , trap_(vrtlfi::pi::SignalCapture::retrieve(module + ".trap.valid"), 1)
    , trap_pc_(vrtlfi::pi::SignalCapture::retrieve(module + ".trap.pc"), 0xffffffffU)
    , trap_cause_(vrtlfi::pi::SignalCapture::retrieve(module + ".trap.cause"), 0xffffffffU)
    , trap_tval_(vrtlfi::pi::SignalCapture::retrieve(module + ".trap.tval"), 0xffffffffU)
{
    TraceConfig settings;
    settings.update_existing(config.getSubConfig(name_));
    const std::string ranges = settings.get(std::string("trace_ranges"));
    if (!ranges.empty())
        for (const auto &range : vrtlfi::util::split_inistring(ranges, ";"))
        {
            const auto interval = vrtlfi::util::split_inistring(range, ":");
            if (interval.size() != 2)
                throw std::invalid_argument("Uquintus trace_ranges requires start:end pairs");
            const auto start = pf::util::lexical_cast<uint64_t>(interval[0]);
            const auto end = pf::util::lexical_cast<uint64_t>(interval[1]);
            ranges_.emplace_back(std::min(start, end), std::max(start, end));
        }
    const auto parse_pc = [](const std::string &value)
    {
        const char *begin = value.data(), *end = begin + value.size();
        const bool hex = value.size() > 2 && value[0] == '0' && (value[1] == 'x' || value[1] == 'X');
        if (hex)
            begin += 2;
        uint32_t pc{};
        const auto result = std::from_chars(begin, end, pc, hex ? 16 : 10);
        if (result.ec != std::errc{} || result.ptr != end)
            throw std::invalid_argument("Uquintus pc_ranges requires unsigned 32-bit decimal or hexadecimal PCs");
        return pc;
    };
    const std::string pc_ranges = settings.get(std::string("pc_ranges"));
    if (!pc_ranges.empty())
        for (const auto &range : vrtlfi::util::split_inistring(pc_ranges, ";"))
        {
            const auto interval = vrtlfi::util::split_inistring(range, ":");
            if (interval.size() != 2)
                throw std::invalid_argument("Uquintus pc_ranges requires start:end pairs");
            const auto start = parse_pc(interval[0]), end = parse_pc(interval[1]);
            pc_ranges_.emplace_back(std::min(start, end), std::max(start, end));
        }
    if (Plugin::logger_)
        Plugin::logger_->set_header("clock_cycle,if_pc,if_data,id_pc,id_data,ex_pc,ex_data,mem_pc,mem_data,"
                                    "wb_pc,wb_data,trap_pc,trap_cause,trap_tval,event_flags,privilege\n");
    if (has_segments())
    {
        sample_handle_ = sc_core::sc_get_curr_simcontext()->create_method_process(
            "sample", false, SC_MAKE_FUNC_PTR(SC_CURRENT_USER_MODULE, sample), this, nullptr);
        sensitive << sample_handle_;
        dont_initialize();
    }
}

void RTLTrace::sample()
{
    const auto cycle = pf_->get_time();
    if (!has_segments() ||
        (!ranges_.empty() && std::none_of(ranges_.begin(), ranges_.end(), [cycle](const auto &range)
                                          { return cycle >= range.first && cycle <= range.second; })))
        return;
    Record row{};
    row.clock_cycle = cycle;
    row.event_flags = reset_.sample() != 0;
    bool pc_match = pc_ranges_.empty();
    for (unsigned i = 0; i < stages_.size(); ++i)
    {
        row.pc[i] = stages_[i].pc.sample();
        row.data[i] = stages_[i].data.sample();
        const bool valid = stages_[i].valid.sample() != 0;
        row.event_flags |= uint32_t(valid) << (i + 1);
        pc_match |= valid && std::any_of(pc_ranges_.begin(), pc_ranges_.end(), [pc = row.pc[i]](const auto &range)
                                         { return pc >= range.first && pc <= range.second; });
    }
    if (!pc_match)
        return;
    row.event_flags |= uint32_t(retire_.sample() != 0) << 6;
    row.event_flags |= uint32_t(exception_.sample() != 0) << 7;
    row.event_flags |= uint32_t(trap_.sample() != 0) << 8;
    row.trap_pc = trap_pc_.sample();
    row.trap_cause = trap_cause_.sample();
    row.trap_tval = trap_tval_.sample();
    row.privilege = privilege_.sample();
    if (Plugin::logger_)
    {
        std::ostringstream stream;
        stream << row.clock_cycle << std::hex;
        for (unsigned i = 0; i < stages_.size(); ++i)
            stream << ",0x" << row.pc[i] << ",0x" << row.data[i];
        stream << ",0x" << row.trap_pc << ",0x" << row.trap_cause << ",0x" << row.trap_tval << ",0x" << row.event_flags
               << ',' << unsigned(row.privilege);
        log(stream.str());
    }
    write_record(row);
}

H5_RTLTrace::H5_RTLTrace(sc_core::sc_module_name name, pf::ProxyFabric const *pf, const std::string &module,
                         const pf::util::Config &config, std::filesystem::path output_path,
                         std::filesystem::path h5_out_file_path, std::filesystem::path h5_group_path)
    : RTLTrace(name, pf, module, config, output_path)
    , h5_handler_(h5_out_file_path, h5_group_path, "rtl", false, false)
{
    h5_handler_.init_base_element_type(
        [](H5::CompType &type)
        {
            type.insertMember("clock_cycle", HOFFSET(Record, clock_cycle), H5::PredType::NATIVE_UINT64);
            const std::array<const char *, 5> stages{ "if", "id", "ex", "mem", "wb" };
            for (unsigned i = 0; i < stages.size(); ++i)
            {
                type.insertMember(std::string(stages[i]) + "_pc", HOFFSET(Record, pc) + i * sizeof(uint32_t),
                                  H5::PredType::NATIVE_UINT32);
                type.insertMember(std::string(stages[i]) + "_data", HOFFSET(Record, data) + i * sizeof(uint32_t),
                                  H5::PredType::NATIVE_UINT32);
            }
            type.insertMember("trap_pc", HOFFSET(Record, trap_pc), H5::PredType::NATIVE_UINT32);
            type.insertMember("trap_cause", HOFFSET(Record, trap_cause), H5::PredType::NATIVE_UINT32);
            type.insertMember("trap_tval", HOFFSET(Record, trap_tval), H5::PredType::NATIVE_UINT32);
            type.insertMember("event_flags", HOFFSET(Record, event_flags), H5::PredType::NATIVE_UINT32);
            type.insertMember("privilege", HOFFSET(Record, privilege), H5::PredType::NATIVE_UINT8);
            return 0;
        });
}
