// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file vp.hpp
/// @date 2023-03-28
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_VP_VP_HPP__
#define __COMMON_VP_VP_HPP__

#include "vp/soc.hpp"

#include "etiss-sc/utils/config.h"
#include "etiss-sc/tlm/generic/reset_gen.h"
#include "etiss-sc/tlm/base/soc.h"

#if VM_TRACE
#include <verilated_vcd_sc.h>
#endif
#include "verilated_vpi.h"

namespace fivp
{
// forwards
class FIVPCore;

class VP
{
  protected:
    fivp::FIVPCore const &fivpcore_;
    etiss::Initializer *etiss_init_;
    etiss_sc::SoCParams soc_params_{};
    uint64_t boot_addr_{ 0x80000080 };

  public:
    sc_core::sc_time const &get_freq(void) const { return freq_; }
    uint64_t get_boot_addr(void) const { return boot_addr_; }

    mutable sc_core::sc_signal<bool> clk_{ "clk" };
    // sc_core::sc_clock clk_; ///< don't use a simple clock, e.g., we do not need a clock signal when fast forwarding
    std::unique_ptr<fivp::SoC> soc_{ nullptr };

  protected:
    sc_core::sc_time freq_{ 10, sc_core::SC_NS };
    sc_core::sc_signal<bool> rst_{ "reset_sig" };

    etiss_sc::ResetGenerator reset_gen_{ "reset_generator", 10, true }; // Active High, VRTL core needs Active Low

    VerilatedVcdSc *tfp_{ nullptr };
    sc_trace_file *sc_tfp_{ nullptr };

  public:
    VP(const etiss_sc::Config &cfg, etiss::Initializer *etiss_init, fivp::FIVPCore const &fivpcore)
        : etiss_init_(etiss_init)
        , fivpcore_(fivpcore)
    {
        boot_addr_ = cfg.getSubConfig("cpu").get<uint64_t>("boot_addr");
        soc_params_.etiss_init_ = etiss_init_;
        soc_params_.bus_params_.num_masters_ = cfg.getSubConfig("bus").get<size_t>("masters");
        soc_params_.bus_params_.num_slaves_ =
            cfg.getSubConfig("bus").get<size_t>("slaves") + (cfg.getSubConfig("rom").get<bool>("enabled") ? 1 : 0);
    }
    virtual ~VP(void) = default;

    virtual void final(void) { soc_->final(); };
};

} // namespace fivp

struct FIVPDefaultConfig : public etiss_sc::Config
{
    FIVPDefaultConfig();
};

#include "experimental/external_uart_device.h"
#include "etiss-sc/utils/config.h"

template <typename transmuxer_t, typename rtl_trace_t, size_t N_TRANSMUXER_TLM_SOCKETS>
class FIVP : public fivp::VP
{
    static constexpr const char *ID_SOC{ PP_TO_STR(FIVP_SOC_NAME) };
    static constexpr const char *ID_VP{ PP_TO_STR(FIVP_VP_NAME) };

  public:
    explicit FIVP(const etiss_sc::Config &cfg, etiss::Initializer *etiss_init, fivp::FIVPCore const &fivpcore);
    virtual ~FIVP(void) = default;

    void setup(vrtlfi::plugin::TlmTrace<N_TRANSMUXER_TLM_SOCKETS> *tlmtrace, rtl_trace_t *rtltrace_faulty,
               rtl_trace_t *rtltrace_ref);

  private:
    // ExternalUARTDevice& uart_device_; //{"uart_device"};
    std::unique_ptr<vpvper::pulpino::ExternalUARTDevice> uart_device_;
    // ExternalI2CDevice i2c_device_{"i2c_device"};
    // ExternalSPIDevice spi_device_{"spi_device"};
    // ExternalGPIODevice gpio_device_{"gpio_device"};
};

#endif
