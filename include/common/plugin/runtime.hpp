// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

#ifndef FIVP_PLUGIN_RUNTIME_HPP
#define FIVP_PLUGIN_RUNTIME_HPP

#include "plugin/plugin.hpp"
#include "util/types.hpp"
#include <list>

namespace pf::plugin
{

// Shared termination configuration and checks. Core adapters decide which
// observations are valid and preserve their signal sampling/check order.
class RuntimeMonitor : public Plugin
{
  public:
    typedef enum RUNTIME_MODE
    {
        INSTRUCTION_CODE = 0,
        PROGRAM_COUNT = 1,
        CYCLE_COUNT
    } runtime_mode_t;

    class RuntimeManagerConfig final : public PluginConfig
    {
      public:
        RuntimeManagerConfig();
    };

    uint64_t get_max_cycles() const { return max_cycles_; }
    std::list<uint64_t> get_exit_addresses() const { return program_counter_breaks_; }
    ret_t init() override;

  protected:
    RuntimeMonitor(const std::string &name, ProxyFabric const *pf, const util::Config &loadcfg,
                   std::filesystem::path output_path);

    // Decode monitors log matches; CVA6's retire monitor remains silent.
    bool check_instruction(uint64_t data, bool log_decode = false);
    bool check_pc(uint64_t pc, bool log_decode = false);
    bool check_cycle_limit(uint64_t cycle, bool log_decode = false);

  private:
    std::list<uint64_t> instruction_data_breaks_;
    std::list<uint64_t> program_counter_breaks_;
    uint64_t max_cycles_;
};

} // namespace pf::plugin

#endif
