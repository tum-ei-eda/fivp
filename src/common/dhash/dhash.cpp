// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

#include "dhash/dhash.hpp"
#include <boost/container_hash/hash.hpp>

namespace fivp
{

std::size_t hash_mro(std::size_t seed, const std::vector<vrtlfi::td::UniqueElementTriplet> &mro)
{
    boost::hash_range(seed, mro.begin(), mro.end());
    return seed;
}

} // namespace fivp

namespace vrtlfi
{
namespace td
{

std::size_t hash_value(const vrtlfi::td::UniqueElementTriplet &x)
{
    std::size_t seed = 0;
    boost::hash_combine(seed, static_cast<size_t>(x.target_id_));
    boost::hash_combine(seed, static_cast<size_t>(x.element_id_));
    boost::hash_combine(seed, static_cast<size_t>(x.val_));
    return seed;
}

} // namespace td
} // namespace vrtlfi