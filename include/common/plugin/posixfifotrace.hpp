// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file posixfifotrace.hpp
/// @date Created on Thu Jun 02 11:33:02 2021
/// @brief posix fifo trace (no passthrough, messages will be gone)
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __VRTLFI_PLUGIN_POSIXFIFOTRACE_HPP__
#define __VRTLFI_PLUGIN_POSIXFIFOTRACE_HPP__

#include "plugin/plugin.hpp"
#include "util/config.hpp"

#include <boost/thread/thread.hpp>
#include <boost/iostreams/device/file_descriptor.hpp>
#include <boost/iostreams/stream.hpp>

// forwards
namespace pf
{
class ProxyFabric;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for all vrtl-fi
namespace vrtlfi
{
////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for proxy fabric plugins
namespace plugin
{

class PosixFifoTrace : public ::pf::plugin::Plugin
{
    class PosixFifoTraceConfig final : public ::pf::plugin::Plugin::PluginConfig
    {
      public:
        PosixFifoTraceConfig(void);
    };

  private:
    bool tracing_terminated_{ false };

    void posixfifoin_thread(void);

  protected:
    std::shared_ptr<boost::thread> thread_{ nullptr };
    std::shared_ptr<boost::iostreams::stream_buffer<boost::iostreams::file_descriptor_source>> fd_fifo_in_{ nullptr };
    std::string fifo_path_{};

  public:
    Plugin::ret_t init(void);
    Plugin::ret_t eval(uint64_t cycle, bool debug = false);
    Plugin::ret_t final(uint64_t cycle);

    PosixFifoTrace(const std::string &name, pf::ProxyFabric const *pf, const ::pf::util::Config &loadcfg,
                   std::filesystem::path output_path = "");
    virtual ~PosixFifoTrace(void);
};

} // namespace plugin
} // namespace vrtlfi

#endif /* __VRTLFI_PLUGIN_POSIXFIFOTRACE_HPP__ */
