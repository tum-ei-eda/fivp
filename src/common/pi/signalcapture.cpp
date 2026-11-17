// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file signalcapture.cpp
/// @date 2021-05-27
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "pi/signalcapture.hpp"
#include <iostream>

std::map<std::string, uint64_t> vrtlfi::pi::SignalCapture::storage_{};

void vrtlfi::pi::SignalCapture::capture(const std::string &uid, uint64_t value)
{
    storage_[uid] = value;
}
uint64_t &vrtlfi::pi::SignalCapture::retrieve(const std::string &uid)
{
    return storage_[uid];
}
extern "C"
{
    ////////////////////////////////////////////////////////////////////////////////////////////////
    /// @brief This method can be called within the Verilator Model
    void vrtlfi_pf_signalreport(const char *uid, long long value)
    {
#ifdef DEBUG_BUILD
        std::cout << "d-sr:" << uid << " - " << value << std::endl;
#endif
        vrtlfi::pi::SignalCapture::capture(uid, static_cast<uint64_t>(value));
    }
}
