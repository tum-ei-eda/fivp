// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file transmux_bhv_dynamic_impl.hpp
/// @date 2024-03-14
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_MULTILEVEL_TRANSMUX_BHV_DYNAMIC_IMPL_HPP__
#define __COMMON_MULTILEVEL_TRANSMUX_BHV_DYNAMIC_IMPL_HPP__

#include "cpu_mux_behavior.hpp"
#include "mask_reference.hpp"

// What we want to do here is make a mixed usage of the direct differential and the dhash based lookup
// * presumbly a per-clock Dhash is too slow, so there is no real benefit of doing it?
// * constructing hashes from the static memory is also quite painful
// * highest benefit is a quick short time-to-mask check after the injection and a possible switch-back to ISS
// * however we should not and must not update the Dhash data base here, because the reference core consumes manipulated
// data,
//   which means we may only update the Dhash, if we have an uncorrupted system state
// ? Do DIFF lookup only at checkpoints?
namespace fivp
{

} // namespace fivp

#endif /*__COMMON_MULTILEVEL_TRANSMUX_BHV_DYNAMIC_IMPL_HPP__*/