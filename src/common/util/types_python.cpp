// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file types_python.cpp
/// @date 2023-09-02
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// wrap all our nice BETTER_ENUM types with Boost Python through maps

#include "util/types.hpp"

#include <boost/python.hpp>
#include <boost/python/suite/indexing/vector_indexing_suite.hpp>
#include <boost/python/suite/indexing/map_indexing_suite.hpp>
#include <map>
#include <list>

#define VEC_NAME boost_vec
#define MAP_TYPE(ENUM_T) map_##ENUM_T
#define VEC_TYPE(ENUM_T) vec_##ENUM_T
#define BOOST_MAP_NAME(ENUM_T) "map_" #ENUM_T
#define BOOST_VEC_NAME(ENUM_T) "vec_" #ENUM_T
#define DEFINE_MAP_TYPE(ENUM_T) typedef std::map<std::string, ENUM_T::_integral> MAP_TYPE(ENUM_T);
#define DEFINE_VEC_TYPE(ENUM_T) typedef std::vector<std::string> VEC_NAME // VEC_TYPE(ENUM_T);
#define BOOST_CLASSIFY_ENUM(ENUM_T)                                                               \
    class_<MAP_TYPE(ENUM_T)>(BOOST_MAP_NAME(ENUM_T)).def(map_indexing_suite<MAP_TYPE(ENUM_T)>()); \
    class_<VEC_NAME>(BOOST_VEC_NAME(ENUM_T)).def(vector_indexing_suite<VEC_NAME>());
//class_<VEC_TYPE(ENUM_T)>(BOOST_VEC_NAME(ENUM_T))                                                    \
        .def(vector_indexing_suite<VEC_NAME>()); //<VEC_TYPE(ENUM_T)>());

DEFINE_VEC_TYPE();

/// \brief this template will be implemented by BOOST_EMIT_ENUM_GET(ENUM_T) and called once you retrieve your ENUM_T as
/// a map in python
template <typename enum_t>
std::map<std::string, typename enum_t::_integral> get_map(void)
{
    std::map<std::string, typename enum_t::_integral> ret{};
    for (const auto &it : enum_t::_values())
    {
        ret[it._to_string()] = it;
    }
    return ret;
}

template <typename enum_t>
VEC_NAME get_keys(void)
{
    VEC_NAME ret{};
    for (const auto &it : enum_t::_values())
    {
        ret.push_back(std::string(it._to_string()));
    }
    return ret;
}

#define BOOST_EMIT_ENUM_GET_MAP_FUNC(ENUM_T) def("get_" BOOST_MAP_NAME(ENUM_T), get_map<ENUM_T>);
#define BOOST_EMIT_ENUM_GET_KEYS_FUNC(ENUM_T) def("get_" BOOST_VEC_NAME(ENUM_T), get_keys<ENUM_T>);

#define THE_BOOST_PYTHON_ENUM_WRAP(ENUM_T) \
    DEFINE_MAP_TYPE(ENUM_T);               \
    /*DEFINE_VEC_TYPE(ENUM_T);*/           \
    BOOST_CLASSIFY_ENUM(ENUM_T);           \
    BOOST_EMIT_ENUM_GET_MAP_FUNC(ENUM_T);  \
    BOOST_EMIT_ENUM_GET_KEYS_FUNC(ENUM_T);

BOOST_PYTHON_MODULE(fivp_types)
{
    using namespace boost::python;
    THE_BOOST_PYTHON_ENUM_WRAP(MainSimulationReturn_type)
    THE_BOOST_PYTHON_ENUM_WRAP(SimulationEventFlags)

    /* These are secondary and are not really usable outside FIVP
    THE_BOOST_PYTHON_ENUM_WRAP(SimulationLevel_type)
    THE_BOOST_PYTHON_ENUM_WRAP(Converge_type)
    THE_BOOST_PYTHON_ENUM_WRAP(FastForward_type)
    THE_BOOST_PYTHON_ENUM_WRAP(FastForwardEvent_type)
    THE_BOOST_PYTHON_ENUM_WRAP(MaskReferenceObject_type)
    THE_BOOST_PYTHON_ENUM_WRAP(MaskReferenceObject_Handler_state_t)
    THE_BOOST_PYTHON_ENUM_WRAP(MuxEvent_type)
    THE_BOOST_PYTHON_ENUM_WRAP(FaultInjection_Status)
    THE_BOOST_PYTHON_ENUM_WRAP(MRO_Check_result)
    THE_BOOST_PYTHON_ENUM_WRAP(RuntimeExitManager_type)
    THE_BOOST_PYTHON_ENUM_WRAP(RuntimeExitManager_Exception_type)
    */
    // in python import the fivp_types.so as a module then
    // >import fivp_types
    // > keys = fivp_types.get_vec_MainSimulationReturn_type()
    // > map = fivp_types.get_map_MainSimulationReturn_type()
    // > dict = {}
    // > for k in keys: dict[k] = map[k]
}
