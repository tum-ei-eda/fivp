// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file signalcapture.hpp
/// @date 2021-05-26
/// @brief signal capture !statics for shared access! Capture signal values globally
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __VRTLFI_PI_SIGNALCAPTURE_HPP__
#define __VRTLFI_PI_SIGNALCAPTURE_HPP__

#include <map>
#include <string>
#include <stdint.h>

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for all vrtl-fi
namespace vrtlfi
{

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for programming interfaces (VPI/DPI)
namespace pi
{

class SignalCapture
{
  protected:
    static std::map<std::string, uint64_t> storage_;

  public:
    // TODO: maybe add exception behavior if storage_ element is not added before simulation?
    static void capture(const std::string &uid, uint64_t value);
    static uint64_t &retrieve(const std::string &uid);
    SignalCapture(void) {}
    virtual ~SignalCapture(void) {}
};

template <typename base_t>
class Signal
{
    uint64_t &data_;
    const uint64_t mask_;
    base_t prv_;
    base_t prv1_;
    base_t prv2_;

  public:
    base_t get_preprevious(void) const { return prv2_; }
    base_t get_previous(void) const { return prv1_; }
    base_t get(void) const { return prv_; }
    base_t read(void) const;
    base_t sample(void);
    Signal(uint64_t &data, uint64_t mask)
        : data_(data)
        , mask_(mask)
        , prv_(0)
        , prv1_(0)
        , prv2_(0)
    {
    }
};

template <typename base_t>
base_t Signal<base_t>::read(void) const
{
    return static_cast<base_t>(data_ & mask_);
}

template <typename base_t>
base_t Signal<base_t>::sample(void)
{
    prv2_ = prv1_;
    prv1_ = prv_;
    prv_ = read();
    return prv_;
}

} // namespace pi

} // namespace vrtlfi

#endif /* __VRTLFI_PI_SIGNALCAPTURE_HPP__ */
