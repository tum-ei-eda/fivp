// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file tlmtrace.hpp
/// @date 2021-05-21
/// @brief tlm trace (custom passthrough)
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __VRTLFI_PLUGIN_TLMTRACE_HPP__
#define __VRTLFI_PLUGIN_TLMTRACE_HPP__

#include "plugin/plugin.hpp"
#include "util/config.hpp"
#include "util/utility.hpp"
#include "util/logging.hpp"

#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>

#include <stdlib.h>
#include <boost/format.hpp>
#include <vector>
#include <algorithm>
#include <numeric>
#include <memory>
#include <string>
#include <stdexcept>

#include "proxyfabric.hpp"

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for all vrtl-fi
namespace vrtlfi
{
////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for proxy fabric plugins
namespace plugin
{
////////////////////////////////////////////////////////////////////////////////////////////////////
/// @class TlmTrace
/// @brief N:1 blocking to blocking in:out tlm channels. Collects N input payloads and forwards to
///        single output channel
template <size_t N_IN = 1>
class TlmTrace : public sc_core::sc_module, public ::pf::plugin::Plugin
{
  protected:
    struct AddrSegment
    {
        const uint64_t start_addr_{ 0 };
        const uint64_t end_addr_{ 0 };
        AddrSegment(uint64_t start_addr, uint64_t end_addr)
            : start_addr_(start_addr <= end_addr ? start_addr : end_addr)
            , end_addr_(start_addr <= end_addr ? end_addr : start_addr)
        {
        }
        inline bool addr_in_range(uint64_t addr) const
        {
            return ((addr >= start_addr_ && addr <= end_addr_) ? true : false);
        }
        inline bool payload_in_range(uint64_t addr, uint64_t payload_size) const
        {
            if (addr_in_range(addr))
            {
                return (((addr + payload_size - 1) <= end_addr_) ? true : false);
            }
            return false;
        }
    };
    std::vector<std::unique_ptr<AddrSegment>> termsegs_{};
    std::vector<std::unique_ptr<AddrSegment>> tracesegs_{};
    std::vector<std::unique_ptr<AddrSegment>> dumpsegs_{};

    struct find_fitting_addrseg
    {
        find_fitting_addrseg(uint64_t addr, uint64_t size)
            : addr(addr)
            , size(size)
        {
        }
        bool operator()(const std::unique_ptr<AddrSegment> &addrseg) { return addrseg->payload_in_range(addr, size); }

      private:
        uint64_t addr, size;
    };

    SC_HAS_PROCESS(TlmTrace);
    class TlmTraceConfig final : public ::pf::plugin::Plugin::PluginConfig
    {
      public:
        TlmTraceConfig(void)
        {
            set("trace_ranges", "");     // {addr0:addr1;addr2;addr3;...addrN-1:addrN}
            set("dump_ranges", "");      // {addr0:addr1;addr2;addr3;...addrN-1:addrN}
            set("terminate_ranges", ""); // stop after a complete transaction within a configured interval
        }
    };

  protected:
    std::array<tlm_utils::simple_target_socket<TlmTrace>, N_IN> target_socket_;
    tlm_utils::simple_initiator_socket<TlmTrace> initiator_socket_{ "is" };

    virtual inline void log_payload(uint64_t addr_pre_route, const tlm::tlm_generic_payload &gp);

    void log_dumpsegments(void);

  public:
    tlm_utils::simple_target_socket<TlmTrace> &get_target_socket(int i = 0) { return this->target_socket_[i]; }
    tlm_utils::simple_initiator_socket<TlmTrace> &get_initiator_socket(void) { return this->initiator_socket_; }

    void b_transport(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay);
    unsigned transport_dbg(tlm::tlm_generic_payload &gp);

    bool get_direct_mem_ptr(tlm::tlm_generic_payload &gp, tlm::tlm_dmi &dmi_data);

    Plugin::ret_t init(void);
    Plugin::ret_t eval(uint64_t cycle, bool debug = false);
    Plugin::ret_t final(uint64_t cycle);

    TlmTrace(const sc_core::sc_module_name name, pf::ProxyFabric const *pf, const ::pf::util::Config &loadcfg,
             std::filesystem::path output_path = "");
    virtual ~TlmTrace(void) = default;
};

template <size_t N_IN>
bool TlmTrace<N_IN>::get_direct_mem_ptr(tlm::tlm_generic_payload &gp, tlm::tlm_dmi &dmi_data)
{
    // DMI would bypass b_transport and therefore the configured stop condition.
    if (!termsegs_.empty())
        return false;
    return initiator_socket_->get_direct_mem_ptr(gp, dmi_data);
}

template <size_t N_IN>
pf::plugin::Plugin::ret_t TlmTrace<N_IN>::init(void)
{
    // log_dumpsegments(); /* no need to log at start of sim? */
    return Plugin::RET::OK;
}

template <size_t N_IN>
pf::plugin::Plugin::ret_t TlmTrace<N_IN>::eval(uint64_t cycle, bool debug)
{
    return Plugin::RET::OK;
}

template <size_t N_IN>
pf::plugin::Plugin::ret_t TlmTrace<N_IN>::final(uint64_t cycle)
{
    log_dumpsegments();
    return Plugin::RET::OK;
}

template <size_t N_IN>
void TlmTrace<N_IN>::log_dumpsegments(void)
{
    tlm::tlm_generic_payload gp;
    std::vector<unsigned char> data;

    gp.set_command(tlm::TLM_READ_COMMAND);
    gp.set_dmi_allowed(true);

    for (const auto &it : dumpsegs_)
    {
        auto addr = it->start_addr_;
        auto data_len = it->end_addr_ - addr + 1;
        data.resize(data_len);
        gp.set_data_length(data_len);
        gp.set_address(addr);
        gp.set_data_ptr(reinterpret_cast<unsigned char *>(data.data()));
        gp.set_streaming_width(data_len); // required otherwise SCC target throws generic error

        transport_dbg(gp);

        assert((gp.get_response_status() == tlm::TLM_OK_RESPONSE) && "TlmTrace failed to dump memory range");

        log_payload(addr, gp);

        gp.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
    }
}

template <size_t N_IN>
void TlmTrace<N_IN>::log_payload(uint64_t addr_pre_route, const tlm::tlm_generic_payload &gp)
{

    if (Plugin::logger_)
    {
        auto ptr = gp.get_data_ptr();
        auto cmd = gp.get_command();
        auto len = gp.get_data_length();
        auto be = gp.get_byte_enable_ptr();
        auto be_len = gp.get_byte_enable_length();
        auto resp = gp.get_response_status();

        std::string data_str = "";
        if (ptr)
        {
            std::vector<unsigned char> dvec(ptr, ptr + len);
            std::for_each(dvec.rbegin(), dvec.rend(),
                          [&str = data_str](auto p) { str += boost::str(boost::format("%02x") % int(p)); });
        }

        std::string be_str = "";
        if (be)
        {
            std::vector<unsigned char> dvec(be, be + be_len);
            std::for_each(dvec.rbegin(), dvec.rend(),
                          [&str = be_str](auto p) { str += boost::str(boost::format("%02x") % int(p)); });
            be_str += ',';
            be_str += pf::util::from_T<unsigned int, pf::util::INTEGRAL>::make(be_len);
        }
        else
        {
            be_str = ",";
        }

        log(pf::util::concatenate(
            // CYCLE
            pf::util::from_T<unsigned int, pf::util::INTEGRAL>::make(pf_->get_time()), ",",
            // CMD
            ((cmd == tlm::TLM_READ_COMMAND) ? "r," : "w,"),
            // ADDR
            boost::str(boost::format("%16x") % addr_pre_route), ",",
            // DATA
            data_str, ",",
            // DATA LEN
            pf::util::from_T<unsigned int, pf::util::INTEGRAL>::make(len), ",",
            // BYTE-ENABLE
            be_str, ',',
            // RESPONSE
            pf::util::from_T<int, pf::util::INTEGRAL>::make(resp), "\n"));
    }
}

template <size_t N_IN>
void TlmTrace<N_IN>::b_transport(tlm::tlm_generic_payload &gp, sc_core::sc_time &delay)
{
    uint64_t addr_pre_route = gp.get_address();
    uint64_t len_pre_route = gp.get_data_length();

    initiator_socket_->b_transport(gp, delay);
    auto addrsegs_it =
        std::find_if(tracesegs_.begin(), tracesegs_.end(), find_fitting_addrseg(addr_pre_route, len_pre_route));
    if (addrsegs_it != tracesegs_.end())
    {
        log_payload(addr_pre_route, gp);
    }
    if (!termsegs_.empty())
    {
        gp.set_dmi_allowed(false);
        addrsegs_it =
            std::find_if(termsegs_.begin(), termsegs_.end(), find_fitting_addrseg(addr_pre_route, len_pre_route));
        if (addrsegs_it != termsegs_.end())
        {
            // Request an orderly state-machine exit; returning EXCEPT from eval
            // would enter final() before the runtime reached END_OF_SIM.
            pf_->request_tlm_termination();
        }
    }
}

template <size_t N_IN>
unsigned TlmTrace<N_IN>::transport_dbg(tlm::tlm_generic_payload &gp)
{
    auto ret = initiator_socket_->transport_dbg(gp);

    return ret;
}

template <size_t N_IN>
TlmTrace<N_IN>::TlmTrace(const sc_core::sc_module_name name, pf::ProxyFabric const *pf, const pf::util::Config &loadcfg,
                         std::filesystem::path output_path)
    : sc_core::sc_module(name)
    , ::pf::plugin::Plugin(static_cast<const char *>(name), pf, loadcfg.getSubConfig(static_cast<const char *>(name)),
                           output_path)
{

    TlmTraceConfig config;
    config.update_existing(loadcfg.getSubConfig(name_));

    std::string ranges_str = config.get(std::string("terminate_ranges"));
    if (!ranges_str.empty())
    {
        for (const auto &range : vrtlfi::util::split_inistring(ranges_str, ";"))
        {
            auto interval = util::split_inistring(range, ":");
            if (interval.size() != 2)
                throw std::invalid_argument("terminate_ranges requires start:end intervals");
            auto start = pf::util::lexical_cast<uint64_t>(interval[0]);
            auto end = pf::util::lexical_cast<uint64_t>(interval[1]);
            termsegs_.push_back(std::make_unique<AddrSegment>(start, end));
        }
    }

    ranges_str = config.get(std::string("trace_ranges"));
    if (ranges_str != "")
    {
        auto ranges = vrtlfi::util::split_inistring(ranges_str, ";");

        for (const auto &range : ranges)
        {
            auto interval = util::split_inistring(range, ":");
            auto end = pf::util::lexical_cast<uint64_t>(interval[0]);
            auto start = pf::util::lexical_cast<uint64_t>(interval[1]);

            auto addrseg = std::make_unique<AddrSegment>(start, end);
            tracesegs_.push_back(std::move(addrseg));
        }
    }

    ranges_str = config.get(std::string("dump_ranges"));
    if (ranges_str != "")
    {
        auto ranges = vrtlfi::util::split_inistring(ranges_str, ";");

        for (const auto &range : ranges)
        {
            auto interval = util::split_inistring(range, ":");
            auto end = pf::util::lexical_cast<uint64_t>(interval[0]);
            auto start = pf::util::lexical_cast<uint64_t>(interval[1]);

            auto addrseg = std::make_unique<AddrSegment>(start, end);
            dumpsegs_.push_back(std::move(addrseg));
        }
    }

    if (pf::plugin::Plugin::logger_)
        pf::plugin::Plugin::logger_->set_header("cycle,cmd,addr,data,data_len,byte_enable,byte_enable_len,response\n");

    for (auto &ts : target_socket_)
    {
        ts.register_b_transport(this, &TlmTrace<N_IN>::b_transport);
        ts.register_transport_dbg(this, &TlmTrace<N_IN>::transport_dbg);
        ts.register_get_direct_mem_ptr(this, &TlmTrace<N_IN>::get_direct_mem_ptr);
    }
}

} // namespace plugin
} // namespace vrtlfi

#endif /* __VRTLFI_PLUGIN_TLMTRACE_HPP__ */
