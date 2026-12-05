// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file fault_injector.hpp
/// @date 2023-04-18
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_MULTILEVEL_FAULT_INJECTOR_HPP__
#define __COMMON_MULTILEVEL_FAULT_INJECTOR_HPP__

#include "etiss/fault/Action.h"
#include "etiss/fault/Injector.h"
#include "etiss/fault/Stressor.h"
#include "etiss/fault/InjectorAddress.h"
#include "etiss/fault/Fault.h"
#include "etiss/fault/Trigger.h"
#include "etiss/VirtualStruct.h"

#include "etiss-sc/tlm/generic/cpu.h"

#include "targetdictionary.hpp"
#include "multilevel/switch_system.hpp"
#include "fivpcore.hpp"

#include "util/types.hpp"

#include <verilated.h>

namespace fivp
{

struct FaultInjectorBase
{
    uid_entry_t fault_uid_{};
    uid_entry_t const &get_fault_uid(void) const { return fault_uid_; }

    fivp::FIVPCore const &fivpcore_;

    mutable std::map<vrtlfi::td::TDentry *, int> inj_status_;
    mutable FaultInjection_Status status_{ FaultInjection_Status::UNDEF };
    FaultInjection_Status const &get_injection_status(void) const { return status_; }
    FaultInjection_Status const &check_injection_status(void) const
    {
        if (status_ == +FaultInjection_Status::ARMED)
        {
            if (verify_injection())
            {
                status_ = FaultInjection_Status::INJECTED;
            }
        }
        return status_;
    } ///< update, then return injection status
    virtual bool verify_injection(void) const = 0;

    virtual void cycle_accuracte_callback(unsigned long time_ps) = 0;

    virtual vrtlfi::td::TDentry const *get_original_target(void) const = 0;
    virtual size_t get_original_target_id(void) const = 0;
    virtual size_t get_original_injection_bit(void) const = 0;
    virtual unsigned long long get_original_injection_cycle(void) const = 0;

    FaultInjectorBase(fivp::FIVPCore const &fivpcore)
        : fivpcore_(fivpcore)
    {
    }
    virtual ~FaultInjectorBase(void) = default;
};

template <typename vRTLmod_API_t, typename vRTLmod_diffAPI_t>
struct FaultInjector : public FaultInjectorBase, public etiss::VirtualStruct // etiss::fault::Injector
{
    fivp::cc_t cc_;

    std::shared_ptr<vRTLmod_API_t> faulty_api_;
    std::shared_ptr<vRTLmod_API_t> reference_api_;
    std::unique_ptr<vRTLmod_diffAPI_t> diff_api_;

    std::shared_ptr<etiss::CPUCore> cpu_core_;

    enum VERILATED_ONEDIM_ID_TYPES
    {
        E_CData_T = 0,
        E_SData_T,
        E_IData_T,
        E_QData_T,
        E_EData_T,
        E_float_T,
        E_double_T,
        E_string_T,
        FIVP_clock_T
    };

    bool verify_injection(void) const override;
    void cycle_accuracte_callback(unsigned long time_ps);
    bool switch_type_is_static_{ false };

    std::map<void *, VERILATED_ONEDIM_ID_TYPES> visited_field_type_ids_;

    virtual std::list<std::string> listFields(void) override
    {
        std::list<std::string> field_list;
        if (!faulty_api_)
        {
            util::logging::LOG_ERROR("FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::FaultInjector(), no connected "
                                     "vRTLmod_API_t to list any fields!");
        }
        else
        {
            for (auto const &[name, target_ptr] : faulty_api_->td_)
            {
                field_list.emplace_back(name);
            }
        }
        return field_list;
    }
    virtual std::list<std::string> listSubInjectors(void) override { return std::list<std::string>{}; }

    virtual etiss::fault::Injector::ptr getSubInjector(const std::string &name) override { return nullptr; }
    virtual etiss::fault::Injector::ptr getParentInjector(void) override { return nullptr; }

    // hopefully we do not need to overload these functions.

    // virtual bool needsCallbacks(void) override;
    // virtual bool cycleAccurateCallback(uint64_t time_ps) override;
    // virtual bool instructionAccurateCallback(uint64_t time_ps) override;

    virtual void *fastFieldAccessPtr(const std::string &name, std::string &errormsg) override;
    // virtual void freeFastFieldAccessPtr(void *) override; < no idea what the purpose of this might have been.
    virtual bool readField(void *fastfieldaccessptr, uint64_t &val, std::string &errormsg) override;
    virtual bool applyAction(const etiss::fault::Fault &fault, const etiss::fault::Action &action,
                             std::string &errormsg) override;

    // virtual bool acceleratedTrigger(const etiss::fault::Trigger &, int32_t fault_id) override;
    virtual bool update_field_access_rights(const etiss::fault::Action &action, std::string &errormsg) override
    {
        auto field = action.getTargetField();
        if (field == "__FIVP_DUMMY_TARGET__")
        {
            return true; // dummy inject does not need access rights.
        }
        auto target_pair = faulty_api_->td_.find(field);
        if (target_pair == faulty_api_->td_.end())
        {
            errormsg +=
                "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::update_field_access_rights() could not find field [";
            errormsg += field;
            errormsg += "]!";
            return false;
        }
        return true;
    };

    vrtlfi::td::TDentry *retrieve_target_from_str(std::string const &field_name) const;

    vrtlfi::td::TDentry *original_injection_target_{ nullptr };
    size_t original_injection_target_id_{ static_cast<size_t>(-1) };
    size_t original_injection_target_bit_{ static_cast<size_t>(-1) };
    unsigned long long original_injection_cycle_{ static_cast<size_t>(-1) };

    vrtlfi::td::TDentry const *get_original_target(void) const { return original_injection_target_; }
    size_t get_original_target_id(void) const { return original_injection_target_id_; }
    size_t get_original_injection_bit(void) const { return original_injection_target_bit_; }
    unsigned long long get_original_injection_cycle(void) const { return original_injection_cycle_; }

    FaultInjector(std::shared_ptr<vRTLmod_API_t> faulty_api, fivp::FIVPCore const &fivpcore,
                  std::shared_ptr<vRTLmod_API_t> reference_api = nullptr);
    virtual ~FaultInjector(void) = default;

    int init(etiss_sc::CPU &iss_cpu, CpuMultiplexerBehavior &mux_bhv);
};

template <typename vRTLmod_API_t, typename vRTLmod_diffAPI_t>
FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::FaultInjector(std::shared_ptr<vRTLmod_API_t> faulty_api,
                                                               fivp::FIVPCore const &fivpcore,
                                                               std::shared_ptr<vRTLmod_API_t> reference_api)
    : FaultInjectorBase(fivpcore)
    , etiss::VirtualStruct(nullptr, [](etiss::VirtualStruct::Field *f) { (void)f; })
    , faulty_api_(faulty_api)
    , reference_api_(reference_api)
{
    if (faulty_api_ && reference_api_)
    {
        diff_api_ = std::make_unique<vRTLmod_diffAPI_t>(*faulty_api, *reference_api_);
    }
}

template <typename vRTLmod_API_t, typename vRTLmod_diffAPI_t>
vrtlfi::td::TDentry *FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::retrieve_target_from_str(
    std::string const &field_name) const
{
    vrtlfi::td::TDentry *return_target{ nullptr };

    auto target_pair = faulty_api_->td_.find(field_name);
    if (target_pair != faulty_api_->td_.end())
    {
        return_target = target_pair->second;
    }
    else if (auto pos = field_name.find("fivp::target_id::"); pos != std::string::npos)
    {
        unsigned long id = -1;
        std::string id_str = field_name.substr(pos + strlen("fivp::target_id::"));
        try
        {
            id = boost::lexical_cast<unsigned long>(id_str);
        }
        catch (boost::bad_lexical_cast &e)
        {
            util::logging::LOG_ERROR("FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::init() could not convert "
                                     "fivp::target_id::<id> to integer id [",
                                     id_str, "]!");
            return nullptr;
        }
        return_target = faulty_api_->td_.at(diff_api_->get_faulty_target(id)->get_name());
        util::logging::LOG_INFO("Resolved target_id[", id_str, "] to target_name[", return_target->get_name(), "]");
    }

    return return_target;
}

template <typename vRTLmod_API_t, typename vRTLmod_diffAPI_t>
int FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::init(etiss_sc::CPU &iss_cpu, CpuMultiplexerBehavior &mux_bhv)
{
    std::string const &xml_fpath = fivpcore_.frontend().get_fi_config_path();

    auto setup_switchsystem = [&](void) -> std::shared_ptr<fivp::SwitchSystemAddressCallback>
    {
        auto switch_system = std::make_shared<fivp::SwitchSystemAddressCallback>();

        // TODO: possibly mount this injector to the cpu_core struct?
        auto mount_successful = etiss::VirtualStruct::root()->mountStruct(
            // faulty_api_->vrtl_.name(),
            "rtl",
            // std::dynamic_pointer_cast<FaultInjector<vRTLmod_API_t>>(shared_from_this())
            std::enable_shared_from_this<etiss::VirtualStruct>::shared_from_this());
        if (!mount_successful)
        {
            util::logging::LOG_ERROR(
                "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::init() failed to mount assigned virtual struct [",
                xml_fpath, "]!");
            status_ = FaultInjection_Status::SETUP_ERROR;
            return nullptr;
        }
        return switch_system;
    };

    auto setup_coroutine = [&](std::shared_ptr<fivp::SwitchSystemAddressCallback> switch_system) -> void
    {
        mux_bhv.register_switch_system(switch_system);
        auto switch_system_coroutine = std::make_shared<fivp::SwitchSystemRoutine>(mux_bhv, switch_system, fivpcore_);
        iss_cpu.get_core()->addPlugin(std::move(switch_system)); // this adds the TranslationPlugin (Instruction
                                                                 // accurate with sparse callbacks on switch address)
        iss_cpu.get_core()->addPlugin(
            std::move(switch_system_coroutine)); // this adds the SwitchCoRoutine that is messaged by the firing
                                                 // TranslationPlugin counting occurences on the switch address
    };

    if (fivpcore_.frontend().get_checkpoint_segment())
    {
        auto switch_system = setup_switchsystem();
        if (!switch_system)
            return -1;
        switch_system->init_cro_refrun(fivpcore_.get_boot_addr());
        setup_coroutine(switch_system);
        return 0; // No stressor, fault trigger, or scan of the per-cycle PC log.
    }

    if (fivpcore_.frontend().get_reference_run_active())
    {
        if (fivpcore_.frontend().get_boot_mode() == +Boot_type::CHECKPOINT)
        {
            if (auto switch_system = setup_switchsystem())
            {
                switch_system->init_cro_refrun(fivpcore_.get_boot_addr());
                setup_coroutine(switch_system);
            }
            else
            {
                util::logging::LOG_ERROR(
                    "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::init() failed to init switch system!");
                return -1;
            }
        }
        else // if (fivpcore_.frontend().get_boot_mode() == +Boot_type::FAST_FORWARD_ISS)
        {
            // TODO: I guess nothing to do here as reference for FAST_FORWARD_ISS is done by another plugin
        }
    }
    else
    {
        if (auto switch_system = setup_switchsystem())
        {

            // Direct RTL boot may run without an injection campaign.
            if (fivpcore_.frontend().get_boot_mode() == +Boot_type::NONE && xml_fpath.empty())
                return 0;

            // get the initial fault from XML
            auto stressor_successful = etiss::fault::Stressor::loadXML(xml_fpath, 0);
            if (!stressor_successful)
            {
                util::logging::LOG_ERROR(
                    "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::init() failed to load faults xml at [", xml_fpath,
                    "]!");
                status_ = FaultInjection_Status::SETUP_ERROR;
                return -1;
            }

            // TODO for Dynamic switching: we assume the arbitrary warm-up is fine
            std::map<int32_t, etiss::fault::Fault> &faults_map = etiss::fault::Stressor::faults();
            if (faults_map.size() != 1)
            {
                std::stringstream ss;
                for (auto const &[id, fault] : faults_map)
                {
                    ss << " - (" << id << ")" << std::endl;
                }
                util::logging::LOG_ERROR(
                    "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::init() found not exactly one fault in [",
                    xml_fpath, "]:", ss.str());
                status_ = FaultInjection_Status::SETUP_ERROR;
                return -2;
            }
            else
            {
                auto &fault = faults_map.begin()->second;
                if (fault.triggers.size() != 1)
                {
                    util::logging::LOG_ERROR("FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::init() found not "
                                             "exactly one Trigger in Fault [",
                                             fault.toString(), "]!");
                    status_ = FaultInjection_Status::SETUP_ERROR;
                    return -3;
                }
                else
                {
                    auto &trigger = fault.triggers[0];
                    if (trigger.getType() != +etiss::fault::Trigger_Type::META_COUNTER)
                    {
                        util::logging::LOG_ERROR("FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::init() top level "
                                                 "Trigger is not a META_COUNTER!");
                        status_ = FaultInjection_Status::SETUP_ERROR;
                        return -4;
                    }
                    else
                    {
                        auto base_occurence = trigger.getTriggerCount();
                        auto const &sub_trigger = trigger.getSubTrigger();
                        auto field_name = sub_trigger.getTriggerField();
                        auto field_value = sub_trigger.getTriggerFieldValue();

                        std::string err;
                        void *found_field = fastFieldAccessPtr(field_name, err);
                        if (found_field == nullptr)
                        {
                            std::stringstream ss;
                            for (auto const &field_name : listFields())
                            {
                                ss << " - " << field_name << std::endl;
                            }
                            util::logging::LOG_ERROR(
                                "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::init() could not find field [",
                                field_name, "] in vRTLmod_API_t:", err, "\n Allowed Fields:\n", ss.str());
                            status_ = FaultInjection_Status::SETUP_ERROR;
                            return -5;
                        }
                        else
                        {
                            // TODO: now recalculate the trigger to match the dynamic switch by generating and adding a
                            // new fault then manipulating the trip count
                            auto fault_field_value = field_value;
                            auto fault_count = base_occurence;
                            auto replace_fault = false;

                            if (fivpcore_.frontend().get_boot_mode() == +Boot_type::CHECKPOINT)
                            {
                                if (field_name == "fivp::clock")
                                {
                                    if (auto ret = switch_system->parse_cro_bin(fivpcore_.frontend().get_cro_path(),
                                                                                fault_field_value))
                                    {
                                        util::logging::LOG_ERROR(
                                            "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::init() could not "
                                            "retrieve unique switch and fault IDs from reference object [",
                                            fivpcore_.frontend().get_cro_path().string(),
                                            "]  for uid (aka. clock cycle) [", std::to_string(fault_field_value),
                                            "] and occurence[", std::to_string(fault_count), "]!");
                                        return -6;
                                    }
                                }
                                else
                                {
                                    if (auto ret = switch_system->parse_cro_bin(fivpcore_.frontend().get_cro_path(),
                                                                                fault_field_value, fault_count,
                                                                                fivpcore_.get_boot_addr()))
                                    {
                                        util::logging::LOG_ERROR(
                                            "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::init() could not "
                                            "retrieve unique switch and fault IDs from reference object [",
                                            fivpcore_.frontend().get_cro_path().string(), "] for PC[",
                                            std::to_string(fault_field_value), "] and occurence[",
                                            std::to_string(fault_count), "]!");
                                        status_ = FaultInjection_Status::SETUP_ERROR;
                                        return -7;
                                    }
                                    replace_fault = true;
                                }
                            }
                            else if (fivpcore_.frontend().get_boot_mode() == +Boot_type::FAST_FORWARD_ISS)
                            {
                                if (auto ret = switch_system->parse_sro(fivpcore_.frontend().get_sro_path(),
                                                                        fault_field_value, fault_count, 10))
                                {
                                    util::logging::LOG_ERROR(
                                        "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::init() could not retrieve "
                                        "unique switch and fault IDs from reference object [",
                                        fivpcore_.frontend().get_sro_path().string(), "] for PC[",
                                        std::to_string(fault_field_value), "] and occurence[",
                                        std::to_string(fault_count), "]!");
                                    status_ = FaultInjection_Status::SETUP_ERROR;
                                    return -8;
                                }
                                replace_fault = true;
                            }
                            if (fivpcore_.frontend().get_boot_mode() == +Boot_type::NONE)
                            {
                                // Preserve the original trigger/count from reset; there is no
                                // SRO/CRO offset and no ISS switching coroutine.
                                fault_uid_ =
                                    uid_data_t{ field_name == "fivp::clock" ? fault_field_value : 0,
                                                field_name == "fivp::clock" ? 0 : fault_field_value, fault_count, 0 };
                            }
                            else
                                fault_uid_ = switch_system->fault_uid_;

                            auto init_inj_status_for_action = [&](auto const &act) -> int
                            {
                                if (act.is_action_on_field())
                                {
                                    auto field_name = act.getTargetField();
                                    auto field_bit = act.getTargetBit();
                                    if (auto target = retrieve_target_from_str(field_name))
                                    {
                                        original_injection_target_ = target;
                                        original_injection_target_id_ = diff_api_->get_id(original_injection_target_);
                                        original_injection_target_bit_ = field_bit;
                                        inj_status_[original_injection_target_] = +FaultInjection_Status::SCHEDULED;
                                    }
                                    else if (field_name == "__FIVP_DUMMY_TARGET__")
                                    {
                                        inj_status_[nullptr] = +FaultInjection_Status::SCHEDULED;
                                    }
                                    else
                                    {
                                        status_ = FaultInjection_Status::SETUP_ERROR;
                                        return -9;
                                    }
                                }
                                return 0;
                            };

                            if (replace_fault)
                            {
                                etiss::fault::Fault new_fault;
                                etiss::fault::Trigger new_subtrigger(
                                    sub_trigger); // sub_trigger->getInjectorAddress(), field_name, field_value);
                                etiss::fault::Trigger new_metacnttrigger(sub_trigger, fault_uid_.occurence_);
                                new_fault.triggers.push_back(new_metacnttrigger);
                                new_fault.actions = fault.actions;

                                new_fault.name_ = fault.name_;

                                for (auto const &act : new_fault.actions)
                                {
                                    if (auto ret = init_inj_status_for_action(act))
                                    {
                                        return ret;
                                    }
                                }

                                etiss::fault::Stressor::addFaultDefinition(new_fault);
                                etiss::fault::Stressor::addFault(new_fault);

                                etiss::fault::Stressor::removeFault(fault); // remove the old fault

                                // inj_status_[target_pair->second.get()] = +FaultInjection_Status::SCHEDULED;
                                status_ = FaultInjection_Status::SCHEDULED;
                            }
                            else
                            {
                                for (auto const &act : fault.actions)
                                {
                                    if (auto ret = init_inj_status_for_action(act))
                                    {
                                        return ret;
                                    }
                                }
                                status_ = FaultInjection_Status::SCHEDULED;
                            }
                        }
                    }
                }
            }
            if (fivpcore_.frontend().get_boot_mode() != +Boot_type::NONE)
                setup_coroutine(switch_system);
        }
        else
        {
            util::logging::LOG_ERROR(
                "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::init() failed to init switch system!");
            return -11;
        }
    }

    return 0;
}

template <typename vRTLmod_API_t, typename vRTLmod_diffAPI_t>
void *FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::fastFieldAccessPtr(const std::string &name,
                                                                          std::string &errormsg)
{
    void *ret = nullptr;

    if (name == "fivp::clock")
    {
        ret = static_cast<void *>(&cc_);
        visited_field_type_ids_[ret] = FIVP_clock_T;
    }
    else
    {
        auto target_pair = faulty_api_->td_.find(name);
        if (target_pair != faulty_api_->td_.end())
        {
            if (target_pair->second)
            {
                // do some really nasty stuff now: try to resolve with dynamic casts until we find an accessible type,
                // i.e. anything that is <= 64-bit verilator type vrtlfi::td::ZeroD_TDentry<CData>
                if (auto specific_target = dynamic_cast<vrtlfi::td::ZeroD_TDentry<CData> *>(target_pair->second)
                    // std::dynamic_pointer_cast<vrtlfi::td::ZeroD_TDentry<CData>>(target_pair->second)
                )
                {
                    ret = static_cast<void *>(&(specific_target->data_));
                    visited_field_type_ids_[ret] = E_CData_T;
                }
                else if (auto specific_target = dynamic_cast<vrtlfi::td::ZeroD_TDentry<SData> *>(target_pair->second)
                         // std::dynamic_pointer_cast<vrtlfi::td::ZeroD_TDentry<SData>>(target_pair->second)
                )
                {
                    ret = static_cast<void *>(&(specific_target->data_));
                    visited_field_type_ids_[ret] = E_SData_T;
                }
                else if (auto specific_target = dynamic_cast<vrtlfi::td::ZeroD_TDentry<IData> *>(target_pair->second)
                         // std::dynamic_pointer_cast<vrtlfi::td::ZeroD_TDentry<IData>>(target_pair->second)
                )
                {
                    ret = static_cast<void *>(&(specific_target->data_));
                    visited_field_type_ids_[ret] = E_IData_T;
                }
                else if (auto specific_target = dynamic_cast<vrtlfi::td::ZeroD_TDentry<QData> *>(target_pair->second)
                         // std::dynamic_pointer_cast<vrtlfi::td::ZeroD_TDentry<QData>>(target_pair->second)
                )
                {
                    ret = static_cast<void *>(&(specific_target->data_));
                    visited_field_type_ids_[ret] = E_QData_T;
                }
                else if (auto specific_target = dynamic_cast<vrtlfi::td::ZeroD_TDentry<EData> *>(target_pair->second)
                         // std::dynamic_pointer_cast<vrtlfi::td::ZeroD_TDentry<EData>>(target_pair->second)
                )
                {
                    ret = static_cast<void *>(&(specific_target->data_));
                    visited_field_type_ids_[ret] = E_EData_T;
                }
                else if (auto specific_target = dynamic_cast<vrtlfi::td::ZeroD_TDentry<float> *>(target_pair->second)
                         // std::dynamic_pointer_cast<vrtlfi::td::ZeroD_TDentry<float>>(target_pair->second)
                )
                {
                    ret = static_cast<void *>(&(specific_target->data_));
                    visited_field_type_ids_[ret] = E_float_T;
                }
                else if (auto specific_target = dynamic_cast<vrtlfi::td::ZeroD_TDentry<double> *>(target_pair->second)
                         // std::dynamic_pointer_cast<vrtlfi::td::ZeroD_TDentry<double>>(target_pair->second)
                )
                {
                    ret = static_cast<void *>(&(specific_target->data_));
                    visited_field_type_ids_[ret] = E_double_T;
                }
                else if (auto specific_target =
                             dynamic_cast<vrtlfi::td::ZeroD_TDentry<std::string> *>(target_pair->second)
                         // std::dynamic_pointer_cast<vrtlfi::td::ZeroD_TDentry<std::string>>(target_pair->second)
                )
                {
                    ret = static_cast<void *>(&(specific_target->data_));
                    visited_field_type_ids_[ret] = E_string_T;
                }
                else
                {
                    fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
                    errormsg =
                        std::string("FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::fastFieldAccessPtr(): Could "
                                    "not find a target with a "
                                    "one-dimensional verilated base type with the name [");
                    errormsg += name;
                    errormsg += "]!";
                }
            }
            else
            {
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
                errormsg = std::string("FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::fastFieldAccessPtr(): target "
                                       "pointer associated with name [");
                errormsg += name;
                errormsg += "] not initialized!";
            }
        }
        else
        {
            fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
            errormsg =
                std::string("FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::fastFieldAccessPtr(): Could not find "
                            "a target with name [");
            errormsg += name;
            errormsg += "]!";
        }
    }
    return ret;
}

template <typename vRTLmod_API_t, typename vRTLmod_diffAPI_t>
bool FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::readField(void *fastfieldaccessptr, uint64_t &val,
                                                                std::string &errormsg)
{
    auto field_type_id = visited_field_type_ids_.find(fastfieldaccessptr);
    if (field_type_id != visited_field_type_ids_.end())
    {
        switch (field_type_id->second)
        {
        case E_CData_T:
            val = static_cast<uint64_t>(*(CData *)fastfieldaccessptr);
            break;
        case E_SData_T:
            val = static_cast<uint64_t>(*(SData *)fastfieldaccessptr);
            break;
        case E_IData_T:
            val = static_cast<uint64_t>(*(IData *)fastfieldaccessptr);
            break;
        case E_QData_T:
            val = static_cast<uint64_t>(*(QData *)fastfieldaccessptr);
            break;
        case E_EData_T:
            val = static_cast<uint64_t>(*(EData *)fastfieldaccessptr);
            break;
            //        case E_EData_T:
            //            val = static_cast<uint64_t>(*(float *)fastfieldaccessptr);
            //            break;
            //        case E_EData_T:
            //            val = static_cast<uint64_t>(*(double *)fastfieldaccessptr);
            //            break;
        case FIVP_clock_T:
            val = cc_;
            break;
        default:
            fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
            errormsg = "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::readField(): found field type id for "
                       "requested field, but the "
                       "type is not supported!";
            return false;
        }
    }
    else
    {
        fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
        std::stringstream x;
        x << "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::readField(): could not find field addressed ["
          << std::hex << "0x" << (unsigned long)fastfieldaccessptr << std::dec << "]!";
        errormsg = x.str();
        return false;
    }
    return true;
}

template <typename vRTLmod_API_t, typename vRTLmod_diffAPI_t>
bool FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::applyAction(const etiss::fault::Fault &fault,
                                                                  const etiss::fault::Action &action,
                                                                  std::string &errormsg)
{
    // todo here we do the arming of the injection tooling. TODO: how arm forever and add injection for ASAP ejection?
    switch (action.getType())
    {
    case etiss::fault::Action::type_t::COMMAND: // handle command
    {
        if (!applyCustomAction)
        {
            fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
            errormsg = getInjectorPath() +
                       ": VirtualStruct::applyCustomAction function not set. cannot handle custom actions.";
            return false;
        }
        return applyCustomAction(fault, action, errormsg);
    }
    case etiss::fault::Action::type_t::MASK:
    {
        auto const &field_name = action.getTargetField();
        if (field_name == "__FIVP_DUMMY_TARGET__")
        {
            // this is a dummy inject, i.e., do not really inject any fault.
            inj_status_[nullptr] = +FaultInjection_Status::ARMED;
            status_ = FaultInjection_Status::ARMED;
        }
        else if (vrtlfi::td::TDentry *target = retrieve_target_from_str(field_name))
        {
            auto &mask_op = action.getMaskOp(); // NOP = 0, AND, OR, XOR, NAND, NOR
            if (mask_op == +etiss::fault::Action_MaskOp::XOR || mask_op == +etiss::fault::Action_MaskOp::OR)
            {
                auto mask_val = action.getMaskValue();
                std::vector<unsigned> target_bits{};
                for (long i = 0; i < target->onedimbits_ && i < 64; ++i)
                {
                    target_bits.push_back((mask_val >> i) & 0x1);
                }
                faulty_api_->prep_inject(
                    *target, target_bits,
                    mask_op == +etiss::fault::Action_MaskOp::OR
                        ? vrtlfi::INJ_TYPE::BIASED_S
                        : vrtlfi::INJ_TYPE::BITFLIP); // TODO could need a biased reset, i.e., val &= ~mask;

#ifndef FORCE_RTL
                if (diff_api_->compare_fast(target) != nullptr)
                {
                    fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
                    status_ = FaultInjection_Status::GENERIC_ERROR;
                    errormsg += "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::applyAction() Fault Injection is not "
                                "clean (diff != 0)!";
                    return false;
                }
                else
#endif
                {
                    target->arm(); // now the next clock cycle evaluation will inject this fault
                    inj_status_[target] = +FaultInjection_Status::ARMED;
                    status_ = FaultInjection_Status::ARMED;
                }
            }
            else
            {
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
                errormsg = "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::applyAction() Action type [";
                errormsg += action.getType()._to_string();
                errormsg += "] with mask [";
                errormsg += mask_op._to_string();
                errormsg += "] not supported!";
                return false;
            }
        }
        else
        {
            fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
            errormsg = "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::applyAction() Action type [";
            errormsg += action.getType()._to_string();
            errormsg += "] failed to find target named [";
            errormsg += field_name;
            errormsg += "]!";
            return false;
        }
    }
    break;
    case etiss::fault::Action::type_t::BITFLIP:
    {
        auto const &field_name = action.getTargetField();
        auto target_bit = action.getTargetBit();
        original_injection_cycle_ = fivpcore_.get_time<fivp::cc_t>();
        if (field_name == "__FIVP_DUMMY_TARGET__")
        {
            // this is a dummy inject, i.e., do not really inject any fault.
            inj_status_[nullptr] = +FaultInjection_Status::ARMED;
            status_ = FaultInjection_Status::ARMED;
        }
        else if (vrtlfi::td::TDentry *target = retrieve_target_from_str(field_name))
        {
            faulty_api_->prep_inject(*target, target_bit, vrtlfi::INJ_TYPE::BITFLIP);

#ifndef FORCE_RTL
            if (diff_api_->compare_fast(target) != nullptr)
            {
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
                status_ = FaultInjection_Status::GENERIC_ERROR;
                errormsg += "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::applyAction() Fault Injection is not "
                            "clean (diff != 0)!";
                return false;
            }
            else
#endif
            {
                target->arm(); // now the next clock cycle evaluation will inject this fault
                inj_status_[target] = +FaultInjection_Status::ARMED;
                status_ = FaultInjection_Status::ARMED;
            }
        }
        else
        {
            fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
            errormsg = "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::applyAction() Action type [";
            errormsg += action.getType()._to_string();
            errormsg += "] failed to find target named [";
            errormsg += field_name;
            errormsg += "]!";
            return false;
        }
    }
    break;
    default:
        fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION);
        errormsg = "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::applyAction() Action type [";
        errormsg += action.getType()._to_string();
        errormsg += "] not supported!";
        return false;
    }

    return true;
}

template <typename vRTLmod_API_t, typename vRTLmod_diffAPI_t>
bool FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::verify_injection(void) const
{
    bool ret_val = false;
    for (auto &[target_ptr, status] : inj_status_)
    {
        if (target_ptr == nullptr)
        {
            // dummy injections are listed in nullptr target. make this injection active.
            ret_val = true;
            status = +FaultInjection_Status::INJECTED;
        }
        else
        {
            for (auto &it : target_ptr->get_cntr())
            {
                if (it > 0)
                {
                    ret_val = true;
                    status = +FaultInjection_Status::INJECTED;
                    break;
                }
                // ret_val |= (it >= 0);
            }
#ifndef FORCE_RTL
            auto ret_ptr = diff_api_->compare_fast(target_ptr);
            if (ret_ptr == nullptr)
            {
                util::logging::LOG_INFO(
                    "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::verify_injection() No fault injection "
                    "noticeable!");
                if (status == +FaultInjection_Status::INJECTED)
                {
                    fivpcore_.set_simulation_event_flag(SimulationEventFlags::FAULT_INJECTION_MASKED_INJECTION);
                    util::logging::LOG_INFO("FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::verify_injection() "
                                            "Fault was injected but masked afterwards.");
                }
                else
                {
                    util::logging::LOG_WARNING("Fault not injected! Fallback out of VRTL synchronous injection!");
                    target_ptr->inject_synchronous();
                    return false; // still return false and let the next call to verify_injection() check if it worked.
                                  // No recursion here!
                }
            }
            else if (ret_ptr != target_ptr)
            {
                fivpcore_.set_simulation_event_flag(SimulationEventFlags::ERROR_FAULT_INJECTION_WRONG_UNIQUE_BIT);
                util::logging::LOG_INFO("FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::verify_injection() Fault "
                                        "injection noticeable, but not in injection target should:[",
                                        target_ptr->get_name(), "], is:[", ret_ptr->get_name(), "]!");
            }
            else
#endif
            {
                // FORCE_RTL omits the differential comparison, not the actual
                // instrumentation counter check. An armed register that has not
                // been written has not received its deferred injection yet.
                if (status == +FaultInjection_Status::INJECTED)
                {
                    fivpcore_.set_simulation_event_flag(SimulationEventFlags::FAULT_INJECTION_SUCCESSFUL);
                    util::logging::LOG_INFO(
                        "FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::verify_injection() success!");
                }
            }
        }
    }
    return ret_val;
}

template <typename vRTLmod_API_t, typename vRTLmod_diffAPI_t>
void FaultInjector<vRTLmod_API_t, vRTLmod_diffAPI_t>::cycle_accuracte_callback(unsigned long time_ps)
{
    // do not delete this! >>>
    cc_ = fivpcore_.get_time<fivp::cc_t>();
    // <<< otherwise fastFieldAccessPtr based FI triggers will fail
    cycleAccurateCallback(time_ps);
}

} // namespace fivp

#endif // __COMMON_MULTILEVEL_FAULT_INJECTOR_HPP__
