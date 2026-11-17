// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file sc_test_vrtlmod.cpp
/// @date 2020-01-25
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "iostream"
#include "systemc.h"
#include "verilated.h"
#include "vrtlmod/Vcv32e40p_vrtlmodapi.hpp"

int sc_main(int argc, char *argv[])
{
    auto gFrame = std::make_unique<Vcv32e40pVRTLmodAPI>();
    return 0;
}
