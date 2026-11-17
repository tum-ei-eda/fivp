// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include "multilevel/checkpoint_restore.hpp"

#include <cassert>
#include <fstream>
#include <vector>

namespace
{

enum class State
{
    initial,
    fast_forward_checkpoint,
    test_active
};

struct Frontend
{
    Boot_type boot{ Boot_type::CHECKPOINT };
    std::filesystem::path path;
    Boot_type get_boot_mode() const { return boot; }
    std::filesystem::path const &get_cro_path() const { return path; }
};

struct Runtime
{
    Frontend options;
    State state{ State::initial };
    mutable unsigned timing_reads{ 0 };
    mutable uint64_t flags{ +SimulationEventFlags::FINISHED_TLM_RANGE };
    mutable std::vector<std::string> calls;

    Frontend const &frontend() const { return options; }
    template <typename T>
    T get_time() const
    {
        ++timing_reads;
        return static_cast<T>(sc_core::sc_time_stamp().to_seconds() / 1e-12);
    }
    void set_simulation_event_flag(SimulationEventFlags flag) const
    {
        assert(state == State::test_active);
        assert(flag == +SimulationEventFlags::CHECKPOINT_RESTORE_SUCCESSFUL);
        assert((calls == std::vector<std::string>{ "enable", "image" }));
        calls.emplace_back("success");
        flags |= flag._to_integral();
    }
};

struct CheckpointRestoreTest : sc_core::sc_module
{
    SC_HAS_PROCESS(CheckpointRestoreTest);

    std::filesystem::path collection;
    bool finished{ false };

    CheckpointRestoreTest(sc_core::sc_module_name name, std::filesystem::path root)
        : sc_module(name)
        , collection(std::move(root))
    {
        // Collection paths contain the index; individual checkpoint paths do not.
        std::filesystem::create_directories(collection / "17");
        std::filesystem::create_directories(collection / "42");
        std::ofstream index(collection / "pc.bin");
        assert(index.good());
        SC_THREAD(run);
    }

    template <bool TraceTiming>
    void invalid_boot()
    {
        for (auto boot : { +Boot_type::NONE, +Boot_type::FAST_FORWARD_ISS })
        {
            Runtime runtime;
            runtime.options.boot = boot;
            runtime.options.path = collection;
            const auto before_time = sc_core::sc_time_stamp();
            const auto before_delta = sc_core::sc_delta_count();
            const auto before_flags = runtime.flags;
            const fivp::uid_entry_t uid{ 42, 0x80, 1, 500 };
            auto result = fivp::detail::restore_checkpoint<TraceTiming>(
                runtime, uid, runtime.state, [] { assert(false && "Invalid boot must not enable tracing"); },
                [](std::filesystem::path const &)
                {
                    assert(false && "Invalid boot must not load an image");
                    return false;
                });
            assert(result == +MuxEvent_type::MUX_SWITCH_ERROR);
            assert(runtime.state == State::initial);
            assert(runtime.flags == before_flags && runtime.calls.empty());
            assert(runtime.timing_reads == 0);
            assert(sc_core::sc_time_stamp() == before_time && sc_core::sc_delta_count() == before_delta);
        }
    }

    template <bool TraceTiming>
    void restore(fivp::uid_entry_t const &uid, bool specific_path, bool image_success, bool delayed_image)
    {
        Runtime runtime;
        runtime.options.path = specific_path ? collection / "17" : collection;
        const auto before_flags = runtime.flags;
        const auto before_time = sc_core::sc_time_stamp();
        const auto before_delta = sc_core::sc_delta_count();
        auto last_time = before_time;
        auto last_delta = before_delta;
        auto result = fivp::detail::restore_checkpoint<TraceTiming>(
            runtime, uid, runtime.state,
            [&]
            {
                assert(runtime.state == State::fast_forward_checkpoint);
                assert(runtime.calls.empty() && runtime.flags == before_flags);
                runtime.calls.emplace_back("enable");
                last_time = sc_core::sc_time_stamp();
                last_delta = sc_core::sc_delta_count();
                if (uid.uid_ == 0)
                {
                    assert(last_time == before_time && last_delta == before_delta);
                }
                else
                {
                    // The stored timestamp is a duration, even when restoration
                    // starts later than time zero. A zero duration still yields.
                    assert(last_time == before_time + sc_core::sc_time(double(uid.time_ps_), sc_core::SC_PS));
                    assert(last_delta == before_delta + 1);
                }
            },
            [&](std::filesystem::path const &path)
            {
                assert(uid.uid_ != 0);
                assert(runtime.state == State::fast_forward_checkpoint);
                assert((runtime.calls == std::vector<std::string>{ "enable" }));
                assert(runtime.flags == before_flags);
                auto expected_path = specific_path ? collection / "17" / ".." : collection;
                expected_path /= std::to_string(uid.uid_);
                assert(path == expected_path);
                runtime.calls.emplace_back("image");
                if (delayed_image)
                {
                    wait(7, sc_core::SC_PS);
                    wait(sc_core::SC_ZERO_TIME);
                    assert(runtime.state == State::fast_forward_checkpoint && runtime.flags == before_flags);
                }
                last_time = sc_core::sc_time_stamp();
                last_delta = sc_core::sc_delta_count();
                return image_success;
            });

        // Publishing success (or failure) must not insert another clock/delta.
        assert(sc_core::sc_time_stamp() == last_time && sc_core::sc_delta_count() == last_delta);
        assert(runtime.timing_reads == (TraceTiming ? 2U : 0U));
        if (uid.uid_ == 0)
        {
            assert(result == +MuxEvent_type::MUX_SWITCH_SKIP);
            assert(runtime.state == State::test_active);
            assert((runtime.calls == std::vector<std::string>{ "enable" }));
            assert(runtime.flags == before_flags);
        }
        else if (image_success)
        {
            assert(result == +MuxEvent_type::MUX_SWITCH_DOWN_DONE);
            assert(runtime.state == State::test_active);
            assert((runtime.calls == std::vector<std::string>{ "enable", "image", "success" }));
            assert(runtime.flags == (before_flags | uint64_t(+SimulationEventFlags::CHECKPOINT_RESTORE_SUCCESSFUL)));
        }
        else
        {
            assert(result == +MuxEvent_type::MUX_SWITCH_ERROR);
            assert(runtime.state == State::fast_forward_checkpoint);
            assert((runtime.calls == std::vector<std::string>{ "enable", "image" }));
            assert(runtime.flags == before_flags);
        }
    }

    template <bool TraceTiming>
    void cases()
    {
        invalid_boot<TraceTiming>();
        // UID zero ignores even a nonzero recorded timestamp and never restores.
        restore<TraceTiming>({ 0, 0x80, 1, 900 }, false, true, false);
        restore<TraceTiming>({ 42, 0x88, 1, 0 }, false, true, false);
        restore<TraceTiming>({ 42, 0x88, 1, 30 }, false, true, false);
        restore<TraceTiming>({ 42, 0x88, 1, 11 }, true, true, true);
        restore<TraceTiming>({ 42, 0x88, 1, 0 }, false, false, false);
        restore<TraceTiming>({ 42, 0x88, 1, 5 }, true, false, true);
    }

    void run()
    {
        // Starting away from zero distinguishes a duration wait from an absolute
        // timestamp correction; both trace policies must keep the same lifecycle.
        wait(100, sc_core::SC_PS);
        cases<false>();
        cases<true>();
        finished = true;
        sc_core::sc_stop();
    }
};

} // namespace

int sc_main(int argc, char **argv)
{
    assert(argc == 2);
    sc_core::sc_set_time_resolution(1, sc_core::SC_PS);
    CheckpointRestoreTest test("checkpoint_restore", argv[1]);
    sc_core::sc_start();
    assert(test.finished);
    std::cout << "Checkpoint restoration preserves path selection, callback order and SystemC timing\n";
    return 0;
}
