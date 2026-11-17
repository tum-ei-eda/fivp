// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file dhash.hpp
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_DHASH_DHASH_HPP__
#define __COMMON_DHASH_DHASH_HPP__

#include "targetdictionary.hpp"
#include <boost/archive/binary_iarchive.hpp>
#include <boost/archive/binary_oarchive.hpp>
#include <boost/serialization/serialization.hpp>
#include <boost/asio.hpp>

#include <iostream> // TODO: replace all with loggers
#include <mutex>

#include "enum.h"

#include "util/logging.hpp"
using namespace fivp::util::logging;

namespace fivp
{

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \brief Perform a ranged (combined) hash over an ORDERED vector of unique element triplets (=MRO)
std::size_t hash_mro(std::size_t seed, std::vector<vrtlfi::td::UniqueElementTriplet> const &mro);

} // namespace fivp

namespace vrtlfi
{
namespace td
{
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \brief
std::size_t hash_value(const vrtlfi::td::UniqueElementTriplet &x);
} // namespace td
} // namespace vrtlfi

namespace dhash
{

struct Request
{
    friend class boost::serialization::access;
    enum class type_t
    {
        NONE = 0,
        CHECK_RO = 1,
        CHECK_MODIFY_MRO = 2
    } type_;

    std::string type_as_string(void) const
    { // BETTER_ENUMS do not work with boost::serialize. What a surprise..
        switch (type_)
        {
        case type_t::NONE:
            return "NONE";
        case type_t::CHECK_RO:
            return "CHECK_RO";
        case type_t::CHECK_MODIFY_MRO:
            return "CHECK_MODIFY_MRO";
        default:
            return "unknown";
        }
    }

    typedef struct raw_payload_data_t
    {
        friend class boost::serialization::access;
        std::size_t sim_sys_hash_;      ///< the hashed system state
        std::size_t sim_vrtl_hash_;     ///< the hashed vRTL
        std::size_t sim_current_cycle_; ///< the current simulation cycle of the client
        std::size_t sim_exp_nmb_;       ///< the experiment number that sent the request.

        template <typename ar_t>
        void serialize(ar_t &ar, const unsigned /*version*/)
        {
            ar & sim_sys_hash_;
            ar & sim_vrtl_hash_;
            ar & sim_current_cycle_;
            ar & sim_exp_nmb_;
        }
    } raw_payload_data_t;

    std::size_t id_;
    raw_payload_data_t payload_;

    template <typename ar_t>
    void serialize(ar_t &ar, const unsigned /*version*/)
    {
        // short int x = type_;
        ar & type_;
        ar & id_;
        ar & payload_;
    }

    Request(void) {}
    Request(std::size_t id)
        : type_{ type_t::NONE }
        , id_{ id }
    {
    }

    Request(type_t type, std::size_t id, std::size_t sys_hash, std::size_t vrtl_hash, std::size_t ccc,
            std::size_t exp_nmb)
        : type_{ type }
        , id_{ id }
        , payload_{ sys_hash, vrtl_hash, ccc, exp_nmb }
    {
    }

    std::string _to_string(void) const
    {
        std::stringstream ss;
        ss << "req: #id[" << id_ << "]\n"
           << "     #type[" << type_as_string() << "]\n"
           << "     #sys_hash[" << payload_.sim_sys_hash_ << "]\n"
           << "     #vrtl_hash[" << payload_.sim_vrtl_hash_ << "]\n"
           << "     #sim_cc[" << payload_.sim_current_cycle_ << "]\n"
           << "     #exp_nmb[" << payload_.sim_exp_nmb_ << "]";
        return ss.str();
    }

    friend std::ostream &operator<<(std::ostream &os, const Request &rhs)
    {
        os << rhs._to_string() << std::endl;
        return os;
    }
};

struct Response
{
    friend class boost::serialization::access;
    enum class type_t
    {
        NONE = 0,
        FOUND = 1,
        NOT_FOUND = 2,
        INVALID_REQUEST = -1,
        TIMEOUT = -2,
        MISMATCHING_ID = -3
    } type_;

    std::string type_as_string(void) const
    {
        switch (type_)
        {
        case type_t::NONE:
            return "NONE";
        case type_t::FOUND:
            return "FOUND";
        case type_t::NOT_FOUND:
            return "NOT_FOUND";
        case type_t::INVALID_REQUEST:
            return "INVALID_REQUEST";
        case type_t::TIMEOUT:
            return "TIMEOUT";
        case type_t::MISMATCHING_ID:
            return "MISMATCHING_ID";
        default:
            return "unknown";
        }
    }

    typedef struct raw_payload_data_t
    {
        friend class boost::serialization::access;
        std::size_t match_sim_cycle_; ///< the matched experiment simulation cycle
        std::size_t match_exp_nmb_;   ///< the experiment number that sent the request.
        template <typename ar_t>
        void serialize(ar_t &ar, const unsigned /*version*/)
        {
            ar & match_sim_cycle_;
            ar & match_exp_nmb_;
        }
    } raw_payload_data_t;

    std::size_t req_id_; ///< ID of the original request this response belongs to
    raw_payload_data_t payload_;

    template <typename ar_t>
    void serialize(ar_t &ar, const unsigned /*version*/)
    {
        ar & type_;
        ar & req_id_;
        ar & payload_;
    }
    Response(void) {}
    Response(std::size_t id)
        : type_{ type_t::NONE }
        , req_id_{ id }
    {
    }

    Response(type_t type, std::size_t id, std::size_t ccc, std::size_t exp_nmb)
        : type_{ type }
        , req_id_{ id }
        , payload_{ ccc, exp_nmb }
    //, match_sim_cycle_{ ccc }
    //, exp_nmb_{ exp_nmb }
    {
    }

    std::string _to_string(void) const
    {
        std::stringstream ss;
        ss << "rsp: #id[" << req_id_ << "]\n"
           << "     #type[" << type_as_string() << "]\n"
           << "     #sim_cc[" << payload_.match_sim_cycle_ << "]\n"
           << "     #exp_nmb[" << payload_.match_exp_nmb_ << "]";
        return ss.str();
    }

    friend std::ostream &operator<<(std::ostream &os, const Response &rhs)
    {
        os << rhs._to_string() << std::endl;
        return os;
    }
};

class DhashCache
{
  public:
    typedef Request::raw_payload_data_t req_pay_t;
    typedef Response::raw_payload_data_t rsp_pay_t;
    typedef std::unordered_map<std::size_t, rsp_pay_t> inner_map_t;
    typedef std::unordered_map<std::size_t, inner_map_t> cache_t;
    cache_t cache_;

    DhashCache(void) = default;
    virtual ~DhashCache(void) {}

    void reset_cache(void) { cache_.clear(); }
    // protected:
    std::mutex mu_; /// mutex to lock the check_update for thread-safety

    template <bool T_MODIFY>
    Response check_update(req_pay_t const &req_payload)
    {
        Response rsp;
        std::lock_guard<std::mutex> lock(mu_);
        auto fouter = cache_.find(req_payload.sim_sys_hash_);
        if (fouter != cache_.end())
        {
            LOG_DEBUG("[DhashCache] SYS CACHE HIT!");
            auto finner = (fouter->second).find(req_payload.sim_vrtl_hash_);
            if (finner != (fouter->second).end())
            {
                // we have a matching lookup
                LOG_DEBUG("[DhashCache] VRTL CACHE HIT!");
                rsp.type_ = Response::type_t::FOUND;
                rsp.payload_ =
                    (finner
                         ->second); ///< we can simply reuse the repositories element value which is a response payload
                return rsp;
            }
            else
            {
                LOG_DEBUG("[DhashCache] VRTL CACHE MISS!");
                // we have this sys hash already, but not yet a vrtl hash for it. APPEND INNER
                if constexpr (T_MODIFY)
                {
                    (fouter->second)
                        .insert({ req_payload.sim_vrtl_hash_,
                                  { req_payload.sim_current_cycle_, req_payload.sim_exp_nmb_ } });
                }
            }
        }
        else
        {
            LOG_DEBUG("[DhashCache] SYS CACHE MISS!");
            if constexpr (T_MODIFY)
            {
                rsp_pay_t first_elem = { req_payload.sim_current_cycle_, req_payload.sim_exp_nmb_ };
                inner_map_t new_slice;
                new_slice.insert({ req_payload.sim_vrtl_hash_, std::move(first_elem) });
                cache_.insert({ req_payload.sim_sys_hash_, std::move(new_slice) });
            }
        }
        rsp.type_ = Response::type_t::NOT_FOUND;
        return rsp;
    }

  public:
    Response handle_request(Request &req)
    {
        LOG_DEBUG("[DhashCache] req:\n", req._to_string());

        Response rsp;
        switch (req.type_)
        {
        case Request::type_t::CHECK_RO: // only check but do not modify the exisiting cache_
            rsp = check_update<false>(req.payload_);
            break;
        case Request::type_t::CHECK_MODIFY_MRO:
            rsp = check_update<true>(req.payload_);
            break;
        case Request::type_t::NONE:
            rsp.type_ = Response::type_t::NONE;
            break;
        default:
            rsp.type_ = Response::type_t::INVALID_REQUEST;
            break;
        }
        rsp.req_id_ = req.id_;

        return std::move(rsp);
    }
};

} // namespace dhash

#endif // __COMMON_DHASH_DHASH_HPP__