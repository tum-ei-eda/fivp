// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file runtime_states.hpp
/// @date 2023-02-12
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_RUNTIME_RUNTIME_STATES_HPP__
#define __COMMON_RUNTIME_RUNTIME_STATES_HPP__

#include "enum.h"
#include <map>
#include <memory>

#include "util/types.hpp"
#include <iostream>

//  STATE-MACHINE
//                 -------------------------------------------------
//                 |   //////////////////	  //////////////////   |   ////////////////////
//                 --->//  next state  //	  //  previous    //   |   //   output       //
//                     //  logic()     //---->//    state     //------>//   logic        //
//            input--->//////////////////     //////////////////       ////////////////////
//

namespace fivp
{
namespace runtime
{

class ProxyRuntime;

BETTER_ENUM(RuntimeState_enum_t, char, INIT = 0, END_OF_SIM, FAST_FORWARD, WARMUP, INJECTION, COOLDOWN, FIN_ISS,
            FIN_RTL, FIN_REF, ERROR)

/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \class RuntimeState
/// \brief Runtime State Base Class
class RuntimeState
{
  public:
    typedef RuntimeState_enum_t type_t;

  protected:
    ProxyRuntime const *rt_;

  public:
    /////////////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief Get the state's enum type
    virtual type_t get_state_type(void) const = 0;
    std::string name(void) const { return get_state_type()._to_string(); }
    /////////////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief This method is called by the runtime environment to calculate the next state (returned)
    virtual type_t next_state_logic(void) = 0;
    /////////////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief This method is called by the runtime environment within its simulation loop
    virtual void action_as_active(void) = 0;
    /////////////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief This method is called by the runtime environment, whenever this state is activated
    virtual void action_on_entry(void) { std::cout << "> " << name() << " enter" << std::endl; }
    /////////////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief This method is called by the runtime environment, whenever this state is deactivated
    virtual void action_on_exit(void) { std::cout << "< " << name() << " exit" << std::endl; }
    /////////////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief Constructor
    /// \param rt @ref ProxyRuntime runtime
    RuntimeState(ProxyRuntime const *rt)
        : rt_(rt)
    {
    }
    /////////////////////////////////////////////////////////////////////////////////////////////////////////
    /// \brief Destructor
    virtual ~RuntimeState(void) {}
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \brief Create a map of all Runtime States
std::map<RuntimeState_enum_t, std::unique_ptr<RuntimeState>> create_RuntimeStateFabric(ProxyRuntime const *rt);

/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \class Init_RuntimeState
/// \brief Initialization Runtime State
class Init_RuntimeState final : public RuntimeState
{
  public:
    type_t get_state_type(void) const override { return RuntimeState::type_t::INIT; };
    type_t next_state_logic(void) override;
    void action_as_active(void) override;

    Init_RuntimeState(ProxyRuntime const *rt)
        : RuntimeState(rt)
    {
    }
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \class EndOfSimulation_RuntimeState
/// \brief Finish/Last State of the Runtime. Handles Wrap-up
class EndOfSimulation_RuntimeState final : public RuntimeState
{
  public:
    type_t get_state_type(void) const override { return RuntimeState::type_t::END_OF_SIM; };
    type_t next_state_logic(void) override;
    void action_as_active(void) override;
    void action_on_entry(void) override;
    EndOfSimulation_RuntimeState(ProxyRuntime const *rt)
        : RuntimeState(rt)
    {
    }
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \class FastForward_RuntimeState
/// \brief Fast forward simulation, a.k.a. Run sim until specific warm-up postition with fast ISS
class FastForward_RuntimeState final : public RuntimeState
{
    MuxEvent_type event_{ MuxEvent_type::UNDEF };

  public:
    type_t get_state_type(void) const override { return RuntimeState::type_t::FAST_FORWARD; };
    type_t next_state_logic(void) override;
    void action_as_active(void) override;
    void action_on_entry(void) override;
    void action_on_exit(void) override;

    FastForward_RuntimeState(ProxyRuntime const *rt)
        : RuntimeState(rt)
    {
    }
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \class WarmUp_RuntimeState
/// \brief Warm-up the RTL module(s) alongside fast forward ISS
class WarmUp_RuntimeState final : public RuntimeState
{
    MuxEvent_type event_{ MuxEvent_type::UNDEF };

  public:
    type_t get_state_type(void) const override { return RuntimeState::type_t::WARMUP; };
    type_t next_state_logic(void) override;
    void action_as_active(void) override;
    void action_on_entry(void) override;
    // void action_on_exit(void) override;

    WarmUp_RuntimeState(ProxyRuntime const *rt)
        : RuntimeState(rt)
    {
    }
};

class Injection_RuntimeState final : public RuntimeState
{
    long time_out_ctr_{ 10 };
    MuxEvent_type event_{ MuxEvent_type::UNDEF };

  public:
    type_t get_state_type(void) const override { return RuntimeState::type_t::INJECTION; };
    type_t next_state_logic(void) override;
    void action_as_active(void) override;
    // void action_on_entry(void) override;
    void action_on_exit(void) override;

    Injection_RuntimeState(ProxyRuntime const *rt)
        : RuntimeState(rt)
    {
    }
};

class CoolDown_RuntimeState final : public RuntimeState
{
    MuxEvent_type event_{ MuxEvent_type::UNDEF };
    long time_out_ctr_{ 100000 };
    long compare_frequency{ 10 };

  public:
    type_t get_state_type(void) const override { return RuntimeState::type_t::COOLDOWN; };
    type_t next_state_logic(void) override;
    void action_as_active(void) override;
    void action_on_entry(void) override;
    void action_on_exit(void) override;

    CoolDown_RuntimeState(ProxyRuntime const *rt)
        : RuntimeState(rt)
    {
    }
};

class FinishOnISS_RuntimeState final : public RuntimeState
{
    MuxEvent_type event_{ MuxEvent_type::UNDEF };

  public:
    type_t get_state_type(void) const override { return RuntimeState::type_t::FIN_ISS; };
    type_t next_state_logic(void) override;
    void action_as_active(void) override;
    virtual void action_on_entry(void);

    FinishOnISS_RuntimeState(ProxyRuntime const *rt)
        : RuntimeState(rt)
    {
    }
};

class FinishOnRTL_RuntimeState final : public RuntimeState
{
    MuxEvent_type event_{ MuxEvent_type::NONE };

  public:
    type_t get_state_type(void) const override { return RuntimeState::type_t::FIN_RTL; };
    type_t next_state_logic(void) override;
    void action_as_active(void) override;

    FinishOnRTL_RuntimeState(ProxyRuntime const *rt)
        : RuntimeState(rt)
    {
    }
};

class FinishAsReference_RuntimeState final : public RuntimeState
{
  public:
    type_t get_state_type(void) const override { return RuntimeState::type_t::FIN_REF; };
    type_t next_state_logic(void) override;
    void action_as_active(void) override;
    virtual void action_on_entry(void);
    FinishAsReference_RuntimeState(ProxyRuntime const *rt)
        : RuntimeState(rt)
    {
    }
};

class Error_RuntimeState final : public RuntimeState
{
  public:
    type_t get_state_type(void) const override { return RuntimeState::type_t::ERROR; };
    type_t next_state_logic(void) override;
    void action_as_active(void) override;
    void action_on_entry(void) override;
    Error_RuntimeState(ProxyRuntime const *rt)
        : RuntimeState(rt)
    {
    }
};

} // namespace runtime
} // namespace fivp

#endif // __COMMON_RUNTIME_RUNTIME_STATES_HPP__
