// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file sc_test_vrtlmod.cpp
/// @date 2020-01-25
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "vrtlmod/Vcva6_vrtlmodapi.hpp"
#include "verilated.h"
#include "systemc.h"
#include "iostream"

int sc_main(int argc, char *argv[])
{
    auto gFrame = std::make_unique<Vcva6VRTLmodAPI>();
}
