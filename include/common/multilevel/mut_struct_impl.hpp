// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file mut_struct_impl.hpp
/// @date 2023-11-08
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_MULTILEVEL_MUT_STRUCT_IMPL_HPP__
#define __COMMON_MULTILEVEL_MUT_STRUCT_IMPL_HPP__

#include "multilevel/cpu_mux_structure.hpp"

// namespace fivp
//{

template <typename TLM_PARENT_T, size_t N_CPU, size_t N_IRQ>
template <typename vRTLmodAPI_t, typename vRTLmod_diffAPI_t>
int fivp::CpuMultiplexerStructure<TLM_PARENT_T, N_CPU, N_IRQ>::setup(std::shared_ptr<vRTLmodAPI_t> faulty_api,
                                                                     fivp::FIVPCore const &fivpcore,
                                                                     CpuMultiplexerBehavior &mux_bhv,
                                                                     std::shared_ptr<vRTLmodAPI_t> reference_api)
{
    CpuMultiplexerStructure<TLM_PARENT_T, N_CPU, N_IRQ>::setup();

    if (fivpcore.frontend().get_reference_run_active())
    {
        if (fivpcore.frontend().get_boot_mode() == +Boot_type::FAST_FORWARD_ISS)
        {
            reference_plugin_ = std::make_shared<fivp::SwitchSystemReferenceCallback>(
                fivpcore.frontend().get_output_directory() / fivpcore.frontend().get_sro_path());
        }
        /*
        else if (fivpcore.frontend().get_boot_mode() == +Boot_type::CHECKPOINT)
        {
            reference_plugin_ = std::make_shared<fivp::CheckpointSystemReferenceCallback>(
                mux_bhv,
                fivpcore, fivpcore.frontend().get_output_directory() + "/" + fivpcore.frontend().get_cro_path());
        }
        else
        {
            // TODO: I guess do nothing? If we do not have a boot mode, we do not need any boot reference objects
        }
        */
        if (reference_plugin_)
        {
            get_iss_cpu().get_core()->addPlugin(reference_plugin_);
        }
    }

    /*
    else
    {
        fault_injector_ =
            fivpcore.createFaultInjection<fivp::FaultInjector<vRTLmodAPI_t, vRTLmod_diffAPI_t>, vRTLmodAPI_t>(
                faulty_api, get_iss_cpu(), mux_bhv, reference_api);
        fault_uid_ = fault_injector_->get_fault_uid();
    }
    */

    fault_injector_ = fivpcore.createFaultInjection<fivp::FaultInjector<vRTLmodAPI_t, vRTLmod_diffAPI_t>, vRTLmodAPI_t>(
        faulty_api, get_iss_cpu(), mux_bhv, reference_api);
    fault_uid_ = fault_injector_->get_fault_uid();

    return 0;
}

template <typename TLM_PARENT_T, size_t N_CPU, size_t N_IRQ>
void fivp::CpuMultiplexerStructure<TLM_PARENT_T, N_CPU, N_IRQ>::setup(void)
{
    if (cpus_created_ != N_CPU)
    {
        XREPORT_FATAL("not enough CPUs created to setup in CpuMultiplexerStructure<>::setup()");
    }
    for (auto &[cpu_name, cpu_ptr] : cpus_)
    {
        // etiss_sc::CPU does not and should not have a clock signal.
        cpu_ptr->clk_i_(cpus_ports_.at(cpu_name)->clk_);
        cpu_ptr->rst_i_(cpus_ports_.at(cpu_name)->rst_);
        // cpu->irq_i_(ports->irq_); would not work for etiss_sc::CPUs
        for (size_t irq_i = 0; irq_i < cpus_ports_.at(cpu_name)->irq_.size(); ++irq_i)
            cpu_ptr->bindIRQ(irq_i, cpus_ports_.at(cpu_name)->irq_[irq_i]);
        // all other ports, e.g., if mux_rtlcpu_ports_t need to be connected manually
    }
}

template <typename TLM_PARENT_T, size_t N_CPU, size_t N_IRQ>
template <typename CPU_T, typename CPU_PORTS_T>
CPU_T const *fivp::CpuMultiplexerStructure<TLM_PARENT_T, N_CPU, N_IRQ>::add_cpu(sc_module_name const name_,
                                                                                etiss_sc::CPUParams &&cpu_params,
                                                                                FIVPCore const &fivpcore)
{
    if (cpus_created_ >= N_CPU)
        XREPORT_FATAL("not enough CPUs in CpuMultiplexerStructure<>::add_cpu()");

    std::string cpu_name = cpu_params.name_;

    auto ports = std::make_unique<CPU_PORTS_T>(cpu_name);
    auto cpu_socks = std::make_unique<mux_cpu_sockets_t<TLM_PARENT_T>>(cpu_name);
    // CPU_T const *ret = cpu.get();
    std::unique_ptr<CPU_T> cpu;

    if constexpr (std::is_same_v<CPU_T, etiss_sc::CPU>)
    {
        cpu = std::make_unique<CPU_T>(name_, std::move(cpu_params));
        cpu->data_sock_i_->bind(cpu_socks->data_sock_t_);
        cpu->instr_sock_i_->bind(cpu_socks->instr_sock_t_);
        cpu->setup();
    }
    else if constexpr (std::is_base_of_v<etiss_sc::CPU, CPU_T>) // might be a derivative of etiss_sc::CPU from fivp,
                                                                // such that we pass the fivpcore reference along
    {
        cpu = std::make_unique<CPU_T>(name_, std::move(cpu_params), fivpcore);
        cpu->data_sock_i_->bind(cpu_socks->data_sock_t_);
        cpu->instr_sock_i_->bind(cpu_socks->instr_sock_t_);
        cpu->setup();
    }
    else
    {
        cpu = std::make_unique<CPU_T>(name_, std::move(cpu_params), fivpcore);
        cpu->setup(*ports, *cpu_socks);
    }

    if constexpr (std::is_base_of_v<etiss_sc::CPU, CPU_T>)
    {
        // ETISS-SC does not interpret the bare ETISS executable's entry-point
        // option. Initialize the ISS explicitly before any instruction runs,
        // so checkpoint boot can reach its callback without a reset trampoline.
        etiss::uint64 entry = etiss::cfg().get<uint64_t>("vp.entry_point", fivpcore.get_boot_addr());
        cpu->get_core()->reset(&entry);
    }

    CPU_T const *ret = cpu.get();

    cpus_[cpu_name] = std::move(cpu);
    cpus_ports_[cpu_name] = std::move(ports);
    cpus_sockets_[cpu_name] = std::move(cpu_socks);

    ++cpus_created_;
    return ret;
}

template <typename TLM_PARENT_T, size_t N_CPU, size_t N_IRQ>
fivp::CpuMultiplexerStructure<TLM_PARENT_T, N_CPU, N_IRQ>::CpuMultiplexerStructure(sc_core::sc_module_name name,
                                                                                   etiss_sc::CPUParams &&cpu_params)
    : etiss_sc::CPUBase(name, std::move(cpu_params))
{
    if (!data_sock_i_)
        data_sock_i_ = std::make_unique<tlm_utils::simple_initiator_socket<CPUBase>>("data_socket");
    if (!instr_sock_i_)
        instr_sock_i_ = std::make_unique<tlm_utils::simple_initiator_socket<CPUBase>>("instr_socket");
}

template <typename TLM_PARENT_T, size_t N_CPU, size_t N_IRQ>
fivp::CpuMultiplexerStructure<TLM_PARENT_T, N_CPU, N_IRQ>::CpuMultiplexerStructure(
    const std::string &name, etiss::Initializer *etiss_init, etiss::InterruptType irq_handler_type)
    : CpuMultiplexerStructure(name, etiss_sc::make_cpu_params_struct(name, etiss_init, N_IRQ, irq_handler_type))
{
}

/************************************************************************
 * helpers for read & write on the data line                            *
 ************************************************************************/

template <typename TLM_PARENT_T, size_t N_CPU, size_t N_IRQ>
template <typename ureg_t>
ureg_t fivp::CpuMultiplexerStructure<TLM_PARENT_T, N_CPU, N_IRQ>::read_corresponding_iss_reg(
    RefinementMap::RegBase<ureg_t> const &vrtl_reg) const
{
    etiss_sc::CPU &iss_cpu = *dynamic_cast<etiss_sc::CPU *>(cpus_.at(ISS_CPU_NAME).get());
    etiss::VirtualStruct &virtual_etiss_core_struct = *iss_cpu.get_core_struct();

    if (auto vreg = virtual_etiss_core_struct.findName(vrtl_reg.get_name()))
    {
        ureg_t data = static_cast<ureg_t>(vreg->read());
        util::logging::LOG_DEBUG("read ISA-REG[", vrtl_reg.get_name(),
                                 "]: ", (sizeof(ureg_t) > 4) ? TO_HEXSTR_0x064(data) : TO_HEXSTR_0x032(data));
        return data;
    }
    else
    {
        fivp::util::logging::LOG_FATAL("fivp::CpuMultiplexerStructure::read_corresponding_iss_reg() - failed to "
                                       "retrieve virtual struct register [",
                                       vrtl_reg.get_name(), "]");
    }
    return -1;
}

template <typename TLM_PARENT_T, size_t N_CPU, size_t N_IRQ>
template <typename ureg_t>
bool fivp::CpuMultiplexerStructure<TLM_PARENT_T, N_CPU, N_IRQ>::write_corresponding_iss_reg(
    RefinementMap::RegBase<ureg_t> const &vrtl_reg, ureg_t data)
{
    etiss_sc::CPU &iss_cpu = *dynamic_cast<etiss_sc::CPU *>(cpus_.at(ISS_CPU_NAME).get());
    etiss::VirtualStruct &virtual_etiss_core_struct = *iss_cpu.get_core_struct();

    if (auto vreg = virtual_etiss_core_struct.findName(vrtl_reg.get_name()))
    {
        fivp::util::logging::LOG_DEBUG("write ISA-REG[", vrtl_reg.get_name(), "] <- ",
                                       (sizeof(ureg_t) > 4) ? TO_HEXSTR_0x064(data) : TO_HEXSTR_0x032(data));
        vreg->write(data);
        return true;
    }
    else
    {
        fivp::util::logging::LOG_FATAL("fivp::CpuMultiplexerStructure::write_corresponding_iss_reg() - failed to "
                                       "retrieve virtual struct register [",
                                       vrtl_reg.get_name(), "]");
    }
    return false;
}

namespace fivp
{
template <typename CPU_MUX_T, typename ureg_t>
ureg_t read_corresponding_iss_reg(CPU_MUX_T &mux, RefinementMap::RegBase<ureg_t> const &vrtl_reg)
{
    etiss_sc::CPU &iss_cpu = mux.get_iss_cpu(); //*dynamic_cast<etiss_sc::CPU *>(mux.cpus_.at(ISS_CPU_NAME).get());
    etiss::VirtualStruct &virtual_etiss_core_struct = *iss_cpu.get_core_struct();

    if (auto vreg = virtual_etiss_core_struct.findName(vrtl_reg.get_name()))
    {
        ureg_t data = static_cast<ureg_t>(vreg->read());
        util::logging::LOG_DEBUG("read ISA-REG[", vrtl_reg.get_name(),
                                 "]: ", (sizeof(ureg_t) > 4) ? TO_HEXSTR_0x064(data) : TO_HEXSTR_0x032(data));
        return data;
    }
    else
    {
        util::logging::LOG_FATAL("fivp::read_corresponding_iss_reg() - failed to retrieve virtual struct register [",
                                 vrtl_reg.get_name(), "]");
    }
    return -1;
    // return mux.read_corresponding_iss_reg<uint32_t>(vrtl_reg);
}

} // namespace fivp

//} // namespace fivp

#endif // __COMMON_MULTILEVEL_MUT_STRUCT_IMPL_HPP__
