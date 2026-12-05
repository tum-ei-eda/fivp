////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file types.hpp
/// @date 2021-02-21
/// @brief Definition of different helper types especially for tandem simulation
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_UTIL_TYPES_HPP__
#define __COMMON_UTIL_TYPES_HPP__

#include "enum.h"
#include <cstdint>

#ifndef FIVP_XLEN
#define FIVP_XLEN 32
#endif
#if FIVP_XLEN != 32 && FIVP_XLEN != 64
#error "FIVP_XLEN must be 32 or 64"
#endif

namespace fivp
{
#if FIVP_XLEN == 64
using xlen_t = uint64_t;
#else
using xlen_t = uint32_t;
#endif

namespace types
{
/// \brief check passed return type value if error
template <typename ret_t>
bool is_error(ret_t const &r)
{
    return (+r) < 0;
}
} // namespace types
} // namespace fivp

// MainSimulationReturn_type:
BETTER_ENUM(MainSimulationReturn_type, int,
            SIMULATION_ERROR = -4 ///< An unrecoverable error during simulation. Do not use this experiment's result in
                                  ///< any way. It is to be treated as an simulation artifact!
            ,
            SETUP_ERROR = -3 ///< An error during setup phase
            ,
            GENERIC_ERROR = -2 ///< A generic or rather non-determined error occured at some point during the simulation
            ,
            UNDEF = -1 ///< UNDEF
            ,
            OK = 0 ///< The simulation finished without any simulation errors (as expected)
)
// SimulationEventFlags:
// clang-format off
BETTER_ENUM(SimulationEventFlags, uint64_t,
            ERROR =                                           0x8000000000000000
            ,
            ERROR_SIMULATION_DATA_CORRUPTED =                 0x8010000000000000
            ,
            ERROR_DIFF_MASK_CHECK =                           0x8001000000000000
            ,
            ERROR_FAULT_INJECTION =                           0x8000100000000000
            ,
            ERROR_FAULT_INJECTION_SETUP =                     0x8000200000000000
            ,
            ERROR_FAULT_INJECTION_WARMUP_TIMEOUT =            0x8000400000000000
            ,
            ERROR_FAULT_INJECTION_WRONG_UNIQUE_BIT =          0x8000800000000000
            ,
            ERROR_TIMEOUT =                                   0x8000010000000000
            ,
            ERROR_DHASH_SELF_REFERENCE =                      0x8000020000000000
            ,
            ERROR_UNKNOWN_EXIT_MANAGER_EXCEPTION =            0x8000001000000000
            ,
            ERROR_DHASH_SERVER_TIMEOUT =                      0x8000002000000000
            ,
            ERROR_DHASH_RESPONSE_VERIFICATION =               0x8000004000000000
            ,
            ERROR_DHASH_REQUEST_INVALID =                     0x8000008000000000
            ,
            ERROR_UNKNOWN_CPU_MUX_ERROR =                     0x8000000100000000
            ,
            ERROR_CHECKPOINT_RESTORE_UNKNOWN =                0x8000000200000000
            ,
            ERROR_CHECKPOINT_CREATE =                         0x8000000400000000
            ,
            ERROR_CHECKPOINT_RESTORE_MISALIGN =               0x8000000800000000
            ,
            UNKNOWN =                                                          0
            ,
            FINISHED_ISS =                                    0x0000000000000001
            ,
            FINISHED_DIFF_MASKED =                            0x0000000000000002
            ,
            FINISHED_MASKED =                                 0x0000000000000004
            ,
            FINISHED_RTL =                                    0x0000000000000008
            ,
            FAULT_INJECTION_SUCCESSFUL =                      0x0000000000000010
            ,
            FAULT_INJECTION_MASKED_INJECTION =                0x0000000000000020
            ,
            FINISHED_DHASH_HIT =                              0x0000000000000040
            ,
            FINISHED_TLM_RANGE =                              0x0000000000000080
            ,
            CHECKPOINT_RESTORE_SUCCESSFUL =                   0x0000000000000100
            ,
            CHECKPOINT_CREATE_SUCCESSFUL =                    0x0000000000000200
            ,
            CHECKPOINT_SEGMENT_CAPTURED =                     0x0000000000000400
            ,
            ENTERED_FIRST_STAGE_COOLDOWN =                    0x0000000000001000
            ,
            ENTERED_SECOND_STAGE_COOLDOWN =                   0x0000000000002000
            ,
            RUNTIME_EXIT_MANAGER_INSTRUCTION_DATA_DECODE =    0x0000000000010000
            ,
            RUNTIME_EXIT_MANAGER_PROGRAM_COUNTER_DECODE =     0x0000000000020000
            ,
            RUNTIME_EXIT_MANAGER_MAX_CYCLE_COUNT =            0x0000000000040000
            ,
            RUNTIME_EXIT_MANAGER_ISS_SIGNALED_FINISHED =      0x0000000000080000
            ,
            RUNTIME_EXIT_MANAGER_ISS_SIGNALED_TERMINATION =   0x0000000000100000
            ,
            RUNTIME_EXIT_DETECTABLE_UNRECOVERABLE_ERROR =     0x0000000000200000
)
// clang-format on
// SimulationLevel_type:
// RTL: Lowest simulation level is Register Transfer Level (RTL)
// ISS: Lowest simulation level is Instruction Set Simulation (ISS)
BETTER_ENUM(SimulationLevel_type, int, UNDEF = 0, RTL, ISS)
// Boot_type:
// NONE: Start simulation on targeted level from usual entry
// CHECKPOINT: Use a reference object to boot directly into a checkpoint state from where the simulation will continue
// FAST_FORWARD_ISS: Start on higher level Instruction Set Simulation (ISS), then switch down to RTL
BETTER_ENUM(Boot_type, int, UNDEF = 0, NONE, CHECKPOINT, FAST_FORWARD_ISS)
// Converge_type:
// NONE: Finish the simulation no matter what happens, i.e., converge on the same level
// TEST_MASK: Finish only iff there is a difference vs. reference, if so finish on active simulation level
// TEST_SWITCHUP: Finish only iff there is a difference vs. reference, try to switch to a higher level and only simulate
// on current level iff a switch would result in fault aliasing (losing information)
BETTER_ENUM(Converge_type, int, UNDEF = 0, NONE, TEST_MASK, TEST_SWITCHUP)
// FastForward_type: Required when in Boot_type::FAST_FORWARD_ISS mode
// TIME_UNTIL: Fast forward control stays with the runtime. Use a fixed time to forward to. The delay time is based on
// the VP's time, i.e., the SystemC time through wait(time). ISS_EVENT: Fast forward control is passed to ISS. The
// runtime waits indefinetely for an event owned the runtime, but triggered by ISS, i.e., wait(iss_event_ff_done).
BETTER_ENUM(FastForward_type, int, UNDEF = 0, TIME_UNTIL, EVENT)
// FastForwardEvent_type:
// NONE: No specific event. May use to signal activity within fast forwarding mechanism
// DONE: Fast forwarding mechanism signals it reached its destination
// ERROR: Generic error. May be used to signal from event publisher (e.g., ISS) to consumer (FIVP) that something went
// wrong and nothing more is to be expected.
BETTER_ENUM(FastForwardEvent_type, int, UNDEF = 0, NONE, DONE, ERROR)
// MaskReferenceObject_type:
// MRO_FS: Use standard file system to host MROs as binary files
// MRO_HDF5: Use a predefined or existing HDF5 database to host MROs
BETTER_ENUM(MaskReferenceObject_type, int, UNDEF = 0, MRO_FS, MRO_HDF5);
// Output_type:
// OUT_FS: Use standard file system to host output files (csv)
// OUT_HDF5: Use a predefined or existing HDF5 database to write output data to
BETTER_ENUM(Output_type, int, UNDEF = 0, FS, HDF5);
BETTER_ENUM(MaskReferenceObject_Handler_state_t, int,
            ERROR = -1 ///< The Handler is in unrecoverable error state. Don't use!
            ,
            UNDEF = 0 ///< This is a generic and should be treated as a Generic error
            ,
            MRO_H_IDLE = 1 ///< The MRO handler is ready for any action
            ,
            MRO_H_FLUSH_PENDING ///< The MRO handler is not busy but there is data pending to be written to the database
            ,
            MRO_H_IO_BUSY ///< The MRO handler is currently busy accessing the MRO data base
)
BETTER_ENUM(H5_DatasetHelper_state_t, int,
            ERROR = -1 ///< The Handler is in unrecoverable error state. Don't use!
            ,
            UNDEF = 0 ///< This is a generic and should be treated as a Generic error
            ,
            MRO_H_IDLE = 1 ///< The MRO handler is ready for any action
            ,
            MRO_H_FLUSH_PENDING ///< The MRO handler is not busy but there is data pending to be written to the database
            ,
            MRO_H_IO_BUSY ///< The MRO handler is currently busy accessing the MRO data base
)
// MuxEvent_type:
// NONE:
//
// ISS_CPU_TERMINATE:
// ISS_CPU_FINISHED:
BETTER_ENUM(
    MuxEvent_type, int,
    PREPARE_SWITCHUP_PIPELINESTALLED =
        -10 ///< The preparation of the switch up was faulty and a stuck pipeline was detected.
    ,
    PREPARE_SWITCHUP_TIMEOUT_ERROR = -9 ///< The preparation of the switch up was faulty, e.g., a timeout that no NOPs
                                        ///< were encounted but pipeline progressed.
    ,
    CHECKPOINT_REFERENCE_RUN_ERROR = -8 ///< Multiplexer signals that the Checkpoint Reference Object generator
                                        ///< encountered a generic error
    ,
    FAULT_INJECT_ERROR = -7 ///< Multiplexer signals that the fault injection process failed, e.g. the injection point
                            ///< was not reached
    ,
    FAULT_INJECT_TIMEOUT_ERROR = -6 ///< Mux signals that the fault injection position has not been reached within an
                                    ///< arbitrary timeout (clock cycles)
    ,
    WARMUP_GENERIC_ERROR = -5 ///< Mux signals that the warm up has encountered some error
    ,
    WARMUP_TIMEOUT_ERROR = -4 ///< Mux signals that the warm up position has not been reached within an arbitrary
                              ///< timeout (clock cycles)
    ,
    MUX_SWITCH_ERROR = -3 ///< Multiplexer signals a switch (up/down) failed, e.g., time out
    ,
    CONVERGE_ERROR = -2 ///< Multiplexer convergation test failed
    ,
    UNDEF = -1 ///< This is a generic and should be treated as a Generic error
    ,
    NONE = 0 ///< No specific event. May use to signal activity within fast forwarding mechanism
    ,
    ISS_CPU_ACTIVE ///< ISS sends a life beat signal
    ,
    ISS_CPU_TERMINATE ///< ISS signals an early termination, e.g., due to error
    ,
    ISS_CPU_FINISHED ///< ISS signals its proxykernel has finished.
    ,
    ISS_CPU_MEMORY_INTERFACE_STUCK ///< ISS signals that its insturcmemory interface or fetch is stalled. FIVP needs to
                                   ///< terminate and should assume a max cycle count
    ,
    MUX_WAIT_TIMEOUT ///< The blocking wait timedout
    ,
    CPU_FASTFORWARD_DONE ///< ISS signals that the fast forward condition was met
    ,
    MUX_SWITCH_DOWN_DONE ///< Multiplexer signals the switch down to RTL was successful
    ,
    MUX_BOOT_CHECKPOINT_DONE ///< Multiplexer signals the switch down via checkpoint to RTL was successful
    ,
    MUX_SWITCH_UP_DONE ///< Multiplexer signals the switch up(/back) to ISS was successful
    ,

    MUX_SWITCH_SKIP ///< Multiplexer signals a switch (up/down) was not possible but may be bypassed/skipped anyway,
                    ///< e.g., small --cro cycle count.
    ,
    WARMUP_DONE ///< Mux signals that the warm up position has been reached
    ,
    FAULT_INJECT_DONE ///< Multiplexer signals the fault injection was performed sucessfully
    ,
    CONVERGE_RTL ///< Multiplexer found that the simulation should converge at RTL
    ,
    CONVERGE_REFERENCE ///< Multiplexer found the simulation can be droppped and reference output assumed (fault
                       ///< masked)
    ,
    CONVERGE_DHASH_HIT ///< Multiplexer found the simulation can be droppped and another experiment referenced via Dhash
    ,

    CONVERGE_MASK_REFERENCE ///< Multiplexer found the simulation can be droppped and another experiment referenced
    ,
    CONVERGE_ISS ///< Multiplexer found that the simulation may be finished at ISS level (µA fault left pipeline)
    ,
    CONVERGE_TERMINATE_TIMEOUT ///< CPU terminated during convergation tests with a timeout
    ,
    CONVERGE_TERMINATE_EXIT ///< CPU terminated during convergation tests with a met exit condition, e.g., decoded
                            ///< `ebreak` instruction
    ,
    CHECKPOINT_REFERENCE_RUN_START ///< Signals that the ISS hold succeeded and now the RTL reference run may start
    ,
    CHECKPOINT_REFERENCE_RUN_DONE ///< Multiplexer signals that the Checkpoint Reference Object generator run finished
                                  ///< without error
    ,
    CHECKPOINT_REFERENCE_RUN_TIMEOUT_ERROR ///< Multiplexer signals that the Checkpoint Reference Object generator
                                           ///< encountered a timeout error
    ,
    PREPARE_SWITCHUP_OK ///< The preparation of the switch up was fine.

)

BETTER_ENUM(FaultInjection_Status, int, UNDEF = 0, SETUP_ERROR, SCHEDULED, ARMED, INJECTED, GENERIC_ERROR)

BETTER_ENUM(MRO_Check_result, int, UNDEF = 0,
            MRO_CHECK_ERROR ///< The Mask Reference Check failed. Potential simulation artifact
            ,
            MRO_CHECK_SELF_MASK ///< The Mask Reference Check noticed a self mask of the current simulation (diff_sim=0)
            ,
            MRO_CHECK_LOOKUP_MASK ///< The Mask Reference Check was able to lookup another experiment with equivalence
            ,
            MRO_CHECK_MISMATCH ///< The Mask Reference Check could not find any matching candidates
            ,
            MRO_CHECK_NO_LOOKUP_POSSIBLE ///< The Mask Reference Check has nothing to lookup. This will be signaled when
                                         ///< there are no other experiments left that are suitable (MRO check optimizes
                                         ///< lookups during runtime)
)

BETTER_ENUM(RuntimeExitManager_type, int,
            ERROR = -2 ///<
            ,
            UNDEF = -1 ///< This is a generic and should be treated as a Generic error
            ,
            CONTINUE = 0 ///<
            ,
            BREAK_TIME_OUT = 1 ///<
            ,
            BREAK_EXIT_CONDITION_MET = 2 ///<
)

BETTER_ENUM(
    RuntimeExitManager_Exception_type, int, GENERIC_ERROR = -2, UNDEF = -1,
    NONE = 0 ///< did not have any exception yet
    ,
    CLOCK_CYCLE_COUNTER = 1 ///< The maximum number of clock cycles was reached
    ,
    PROGRAM_COUNTER_DECODE = 2 ///< A certain program counter value was found in the decode stage address register
    ,
    INSTRUCTION_DATA_DECODE = 3 ///< A certain instruction word value was found in the decode stage data register
    ,
    DETECTABLE_UNRECOVERABLE_FAULT =
        4 ///< Some part of the system (e.g., bus interface or illegal instruction in decode) has detected a fault. We
          ///< should not consider this fault as an SDC later, but more so a state the system may stop be recovered from
)

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief enum class defining Simulation Modes
enum class SimulationMode
{
    etiss,
    vrtl,
    vrtlmod,
    tandem,
    switch_with_ref,
    switch_without_ref
};

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief enum class defining CPU Types
enum class CPUType
{
    iss_core,
    vrtl_core,
    ref_vrtl_core
};

#endif /* __COMMON_UTIL_TYPES_HPP__ */
