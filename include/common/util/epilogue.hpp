// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file epilogue.hpp
/// @date 2023-09-08
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_UTIL_EPILOGUE_HPP__
#define __COMMON_UTIL_EPILOGUE_HPP__

#include "util/types.hpp"

namespace util
{

struct Epilogue
{
    uint64_t trigger_{ 0 };

    virtual int flush(void) = 0;

    int flush_if(uint64_t simflags)
    {
        if (simflags & trigger_)
        {
            return flush();
        }
        return 0;
    }
    void set_simflag_trigger(SimulationEventFlags f) { trigger_ |= +f; }
    void set_simflag_triggers(uint64_t fs) { trigger_ |= fs; }
    Epilogue(void) = default;
    virtual ~Epilogue(void) = default;
};

} // namespace util

#endif //__COMMON_UTIL_EPILOGUE_HPP__
