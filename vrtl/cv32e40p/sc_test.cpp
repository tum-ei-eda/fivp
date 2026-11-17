// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file sc_test.cpp
/// @date 2020-01-25
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "Vcv32e40p_top.h"
#include "iostream"
#include "systemc.h"
#include "verilated.h"

int sc_main(int argc, char *argv[])
{
    auto x = std::make_shared<Vcv32e40p_top>("cv32e40p");
    return 0;
}
