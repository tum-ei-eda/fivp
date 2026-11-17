// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "pf/plugin/runtime.hpp"

RuntimeManager::RuntimeManager(const std::string &name, pf::ProxyFabric const *pf, const std::string &module,
                               const pf::util::Config &config, std::filesystem::path output_path)
    : RuntimeMonitor(name, pf, config, output_path)
    , pc_(vrtlfi::pi::SignalCapture::retrieve(module + ".wb.pc"), 0xffffffffU)
    , instruction_(vrtlfi::pi::SignalCapture::retrieve(module + ".wb.idata"), 0xffffffffU)
    , reset_(vrtlfi::pi::SignalCapture::retrieve(module + ".reset"), 1)
    , retire_(vrtlfi::pi::SignalCapture::retrieve(module + ".wb.retire"), 1)
    , exception_(vrtlfi::pi::SignalCapture::retrieve(module + ".wb.exception"), 1)
{
}

pf::plugin::Plugin::ret_t RuntimeManager::eval(uint64_t cycle, bool)
{
    // Speculative fetch/decode and asynchronous interrupts do not identify a
    // completed instruction. WB exception_fire includes EBREAK/ECALL traps.
    if ((!reset_.sample() && (retire_.sample() || exception_.sample()) &&
         (check_instruction(instruction_.sample()) || check_pc(pc_.sample()))) ||
        check_cycle_limit(cycle))
        return Plugin::RET::EXCEPT;
    return Plugin::RET::OK;
}
