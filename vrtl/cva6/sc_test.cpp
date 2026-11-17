// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file sc_test_vrtlmod.cpp
/// @date 2020-01-25
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "Vcva6.h"
#include "verilated.h"
#include "systemc.h"
#include "iostream"

int sc_main(int argc, char *argv[])
{
    auto x = std::make_shared<Vcva6>("ariane");
    return (0);
}
