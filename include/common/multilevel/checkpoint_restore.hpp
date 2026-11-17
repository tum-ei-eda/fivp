// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#ifndef FIVP_MULTILEVEL_CHECKPOINT_RESTORE_HPP
#define FIVP_MULTILEVEL_CHECKPOINT_RESTORE_HPP

#include "multilevel/switch_system.hpp"
#include "util/logging.hpp"
#include "util/types.hpp"
#include <systemc>
#include <filesystem>
#include <iostream>

namespace fivp::detail
{

// Shared checkpoint boot lifecycle. The backend restores its model, memory and
// interfaces in restore_image, retaining its own cooldown/hash/alignment policy.
// Preserve the existing duration wait (including a delta for nonzero UID/time=0),
// and publish success immediately after restoration, without a trailing wait.
template <bool TraceTiming, typename Runtime, typename State, typename Enable, typename Restore>
MuxEvent_type restore_checkpoint(Runtime const &runtime, uid_entry_t const &uid, State &state, Enable &&enable_tracing,
                                 Restore &&restore_image)
{
    if (runtime.frontend().get_boot_mode() != +Boot_type::CHECKPOINT)
        return MuxEvent_type::MUX_SWITCH_ERROR;

    state = State::fast_forward_checkpoint;
    if (uid.uid_ != 0)
    {
        if constexpr (TraceTiming)
            util::logging::LOG_DEBUG("[CRB] Set-advance sim. time to cc[", std::to_string(uid.time_ps_), "]");
        sc_core::wait(uid.time_ps_, sc_core::SC_PS);
    }
    if constexpr (TraceTiming)
        util::logging::LOG_DEBUG("[CRB] Set boot checkpoint at cc[",
                                 std::to_string(runtime.template get_time<unsigned long long>()), "], (",
                                 std::to_string(runtime.template get_time<double>()), ")");

    enable_tracing();
    std::cout << uid._self() << std::endl;
    if (uid.uid_ == 0)
    {
        state = State::test_active;
        return MuxEvent_type::MUX_SWITCH_SKIP;
    }

    std::filesystem::path path{ runtime.frontend().get_cro_path() };
    if (!std::filesystem::exists(path / "pc.bin"))
        path /= ".."; // A specific checkpoint directory was supplied.
    path /= std::to_string(uid.uid_);
    if (!restore_image(path))
        return MuxEvent_type::MUX_SWITCH_ERROR;

    state = State::test_active;
    runtime.set_simulation_event_flag(SimulationEventFlags::CHECKPOINT_RESTORE_SUCCESSFUL);
    return MuxEvent_type::MUX_SWITCH_DOWN_DONE;
}

} // namespace fivp::detail

#endif
