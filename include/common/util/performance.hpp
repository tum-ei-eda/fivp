// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file performance.hpp
/// @date 2023-09-07
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_UTIL_PERFORMANCE_HPP__
#define __COMMON_UTIL_PERFORMANCE_HPP__

#include <chrono>
#include "util/logging.hpp"
#include <H5Cpp.h>

namespace fivp
{
namespace util
{

///! Beware this is a "lazy" Singleton

class Performance_Measurements_Handler
{
    template <class dur_t = std::chrono::microseconds>
    class PerfTimer
    {
        const std::chrono::time_point<std::chrono::steady_clock> s_;
        mutable std::chrono::time_point<std::chrono::steady_clock> e_;
        enum class STATE
        {
            IDLE,
            STARTED,
            STOPPED
        } mutable state_{ STATE::IDLE };

      public:
        dur_t read(void) const { return std::chrono::duration_cast<dur_t>(stop() - s_); }
        void start(void) const { state_ = STATE::STARTED; }
        const std::chrono::time_point<std::chrono::steady_clock> &stop(void) const
        {
            if (state_ == STATE::STARTED)
                e_ = std::chrono::steady_clock::now();
            state_ = STATE::STOPPED;
            return e_;
        }
        PerfTimer()
            : s_{ std::chrono::steady_clock::now() }
        {
            start();
        }
    };

  public:
    // Main Timers
    PerfTimer<> const &launch() const
    {
        static PerfTimer<> i_{};
        return i_;
    }
    PerfTimer<> const &setup() const
    {
        static PerfTimer<> i_{};
        return i_;
    }
    PerfTimer<> const &simulation() const
    {
        static PerfTimer<> i_{};
        return i_;
    }
    PerfTimer<> const &epilogue() const
    {
        static PerfTimer<> i_{};
        return i_;
    }

    // Secondary Timers
    PerfTimer<> const &fastforward() const
    {
        static PerfTimer<> i_{};
        return i_;
    }
    PerfTimer<> const &warmup() const
    {
        static PerfTimer<> i_{};
        return i_;
    }
    PerfTimer<> const &testconverge() const
    {
        static PerfTimer<> i_{};
        return i_;
    }
    PerfTimer<> const &cooldown() const
    {
        static PerfTimer<> i_{};
        return i_;
    }

  public:
    typedef struct __attribute__((packed, aligned(4))) raw_payload_data_t
    {
        int64_t launch_;
        int64_t setup_;
        int64_t simulation_;
        int64_t epilogue_;
        int64_t fastforward_;
        int64_t warmup_;
        int64_t test_;
        int64_t cooldown_;
    } raw_payload_data_t;

    raw_payload_data_t get(void) const
    {
        raw_payload_data_t s{ .launch_ = launch().read().count(),
                              .setup_ = setup().read().count(),
                              .simulation_ = simulation().read().count(),
                              .epilogue_ = epilogue().read().count(),
                              .fastforward_ = fastforward().read().count(),
                              .warmup_ = warmup().read().count(),
                              .test_ = testconverge().read().count(),
                              .cooldown_ = cooldown().read().count() };
        return s;
    }

    template <typename h5_helper_t>
    int init_h5_writer(h5_helper_t &h) const
    {
        return h.init_base_element_type(
            [&](H5::CompType &h5_element_t) -> int
            {
                h5_element_t.insertMember("launch_us", HOFFSET(raw_payload_data_t, launch_),
                                          H5::PredType::NATIVE_INT64);
                h5_element_t.insertMember("setup_us", HOFFSET(raw_payload_data_t, setup_), H5::PredType::NATIVE_INT64);
                h5_element_t.insertMember("simulation_us", HOFFSET(raw_payload_data_t, simulation_),
                                          H5::PredType::NATIVE_INT64);
                h5_element_t.insertMember("epilogue_us", HOFFSET(raw_payload_data_t, epilogue_),
                                          H5::PredType::NATIVE_INT64);
                h5_element_t.insertMember("fastforward_us", HOFFSET(raw_payload_data_t, fastforward_),
                                          H5::PredType::NATIVE_INT64);
                h5_element_t.insertMember("warmup_us", HOFFSET(raw_payload_data_t, warmup_),
                                          H5::PredType::NATIVE_INT64);
                h5_element_t.insertMember("test_us", HOFFSET(raw_payload_data_t, test_), H5::PredType::NATIVE_INT64);
                h5_element_t.insertMember("cooldown_us", HOFFSET(raw_payload_data_t, cooldown_),
                                          H5::PredType::NATIVE_INT64);
                return 0;
            });
    }

    static Performance_Measurements_Handler &i(void)
    {
        static Performance_Measurements_Handler _i;
        return _i;
    }
    Performance_Measurements_Handler(Performance_Measurements_Handler const &) = delete;
    void operator=(Performance_Measurements_Handler const &) = delete;

  protected:
    Performance_Measurements_Handler(void) { launch(); }
};

} // namespace util

} // namespace fivp

#endif
