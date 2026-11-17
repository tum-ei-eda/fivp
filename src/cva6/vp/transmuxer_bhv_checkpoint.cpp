// SPDX-License-Identifier: Apache-2.0
// Copyright 2022 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cva6/vp/transmuxer_bhv_checkpoint.cpp
/// @date 2023-11-20
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "vp/transmuxer.h"
#include <stdexcept>

// Explicitly unsupported: serializing the Verilated core alone omits the
// external AXI bridge, in-flight transactions and device state. Fail before
// producing checkpoint files or reporting checkpoint creation success.
MuxEvent_type TransMuxer::do_construct_cros(std::list<unsigned long> const &)
{
    XREPORT_FATAL("CVA6 checkpoint construction requires validated AXI/device serialization");
    return MuxEvent_type::MUX_SWITCH_ERROR;
}
MuxEvent_type TransMuxer::do_switch_down_checkpoint(fivp::uid_entry_t)
{
    XREPORT_FATAL("CVA6 checkpoint restore requires validated AXI/device restoration");
    return MuxEvent_type::MUX_SWITCH_ERROR;
}

#if defined(SYS_DIFF)
std::vector<vrtlfi::td::UniqueElementTriplet> TransMuxer::generate_system_diff(std::filesystem::path const &)
{
    throw std::runtime_error("CVA6 system diff requires validated checkpoint/device restoration");
}
#endif
