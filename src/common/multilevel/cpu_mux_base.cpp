// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cpu_mux_base.cpp
/// @date 2023-04-03
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "multilevel/cpu_mux_base.hpp"

namespace etiss_sc
{

CPUParams make_cpu_params_struct(const std::string &name, etiss::Initializer *etiss_init, size_t num_irqs,
                                 etiss::InterruptType irq_handler_type)
{
    CPUParams ret;
    ret.name_ = name;
    ret.etiss_init_ = etiss_init;
    ret.num_irqs_ = num_irqs;
    ret.irq_handler_type_ = irq_handler_type;
    return ret;
}

CPUParams make_cpu_params_struct(const CPUParams &cpr, std::string const &new_name)
{
    CPUParams ret;
    ret.name_ = new_name;
    ret.etiss_init_ = cpr.etiss_init_;
    ret.num_irqs_ = cpr.num_irqs_;
    ret.irq_handler_type_ = cpr.irq_handler_type_;
    return ret;
}

} // namespace etiss_sc
